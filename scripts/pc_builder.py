#!/usr/bin/env python3
"""Núcleo do launcher de PC: traduz e compila o jogo e devolve o zip do código traduzido.

    python scripts/pc_builder.py build --exe re5dx9.clean.exe --sdk S --out RE5-jogo-decompilado.zip
    python scripts/pc_builder.py check --sdk S
    python scripts/pc_builder.py clean

O jogador dá só o executável do jogo sem proteção (ou a pasta que o tem). O builder devolve UM zip
pequeno com o que o APK não pode levar: o código traduzido já compilado (re5pack/libre5.so), o
manifesto e o próprio executável de que ele foi gerado. No celular o app extrai esse zip na pasta do
jogo; o jogo (nativePC_MT) e os mods entram pelos caminhos de sempre e não passam por aqui.

Modelo legal (docs/PLANO_APP_ANDROID.md, seção 1): nada derivado do jogo é distribuído. O código
traduzido nasce aqui, na máquina de quem tem o jogo; o lixo da tradução (dezenas de milhões de linhas
de C, objetos, catálogo) é apagado ao fim. Os arquivos do jogador nunca são alterados: o zip é um
arquivo novo, fora da pasta do executável.

O SDK (scripts/make_sdk.py) traz tudo que NÃO deriva do jogo já compilado, com o compilador. Aqui só o
código do jogo é compilado e ligado a ele; não há CMake, Ninja nem Python no PC do jogador além do que
vai dentro do executável do launcher.
"""
import argparse
import concurrent.futures
import hashlib
import json
import os
import shutil
import subprocess
import sys
import threading
import time
import zipfile

import re5common as rc

MARKER = ".re5-builder-workdir"
CLEAN_EXE = "re5dx9.clean.exe"
PACK_DIR = "re5pack"
PACK_FORMAT = 1
# Contrato entre o libre5.so do pacote e o app (funções nativas chamadas pelo Java, formato do manifesto).
# Tem que ser igual a PackManager.ABI no app (tests/python/test_pc_builder.py confere). Suba os dois juntos
# quando uma mudança no app ou no runtime quebrar libre5.so antigos.
PACK_ABI = 2
PACK_RELEASE = "0.3"     # versão do port: o app só aceita código compilado pela mesma (PackManager.RELEASE)
SDK_VERSION = 2
STEPS = ("catalogo", "lift", "compilar", "ligar", "empacotar", "limpar")


class BuilderError(Exception):
    """Falha esperada, com mensagem para o jogador (sem traceback)."""


# ---------------------------------------------------------------- caminhos e limpeza

def _real(p):
    return os.path.normcase(os.path.realpath(os.path.abspath(p)))


def _inside(child, parent):
    c, p = _real(child), _real(parent)
    return c == p or c.startswith(p + os.sep)


def data_root():
    """Pasta de dados do RecompLauncher ({data}, RECOMPLAUNCHER_DATA), ou None fora dele. Sob o launcher tudo que o
    builder grava (trabalho, cache, o zip do código) fica aqui: o launcher move, faz backup e desinstala só essa pasta."""
    d = os.environ.get("RECOMPLAUNCHER_DATA")
    return os.path.abspath(d) if d else None


def default_work_dir():
    d = data_root()
    if d:
        return os.path.join(d, "work")
    base = os.environ.get("LOCALAPPDATA") or os.path.join(os.path.expanduser("~"), ".cache")
    return os.path.join(base, "re5-builder", "work")


def default_output_zip():
    """Onde o RE5-jogo-decompilado.zip cai por padrão sob o RecompLauncher ({data}/output); None fora dele."""
    d = data_root()
    return os.path.join(d, "output", "RE5-jogo-decompilado.zip") if d else None


def game_arg(argv):
    """O --game <caminho> (ou --game=<caminho>) da linha de comando: o executável do jogo (ou a pasta que o tem), para
    o RecompLauncher e atalhos abrirem o RE5Builder já com ele escolhido. None se não veio."""
    for i, a in enumerate(argv):
        if a == "--game" and i + 1 < len(argv):
            return argv[i + 1]
        if a.startswith("--game="):
            return a[len("--game="):] or None
    return None


def check_work_dir(work_dir, game_dir=None):
    """Recusa pasta de trabalho que possa conter ou ser a do jogo."""
    w = _real(work_dir)
    if os.path.dirname(w) == w:
        raise BuilderError("a pasta de trabalho não pode ser a raiz do disco.")
    if game_dir and (_inside(w, game_dir) or _inside(game_dir, w)):
        raise BuilderError("a pasta de trabalho não pode ficar dentro da pasta do jogo (nem conter a "
                           f"pasta do jogo): {work_dir}")
    return w


def make_work_dir(work_dir, game_dir=None):
    w = check_work_dir(work_dir, game_dir)
    if os.path.isdir(w) and os.listdir(w) and not os.path.exists(os.path.join(w, MARKER)):
        raise BuilderError(f"{work_dir} já existe, não está vazia e não é de um builder anterior.")
    os.makedirs(w, exist_ok=True)
    with open(os.path.join(w, MARKER), "w", encoding="utf-8") as f:
        f.write("pasta de trabalho do re5 builder; pode ser apagada\n")
    return w


def remove_work_dir(work_dir, game_dir=None):
    """Apaga a pasta de trabalho. Só apaga com o marcador e fora da pasta do jogo."""
    if not os.path.isdir(work_dir):
        return False
    w = check_work_dir(work_dir, game_dir)
    if not os.path.exists(os.path.join(w, MARKER)):
        raise BuilderError(f"{work_dir} não tem o marcador do builder; não vou apagar.")
    if os.path.islink(work_dir):
        raise BuilderError(f"{work_dir} é um link; não vou apagar.")
    shutil.rmtree(w, onerror=_chmod_retry)
    return True


def _chmod_retry(func, path, _exc):
    os.chmod(path, 0o700)
    func(path)


# ---------------------------------------------------------------- o executável do jogador

def find_clean_exe(path):
    """O executável: o próprio arquivo, ou o re5dx9.clean.exe dentro da pasta informada."""
    if os.path.isfile(path):
        return path
    for name in (CLEAN_EXE, os.path.join("bin_input", CLEAN_EXE)):
        p = os.path.join(path, name)
        if os.path.isfile(p):
            return p
    return None


def validate_exe(path, ref_pages=None):
    """Confere o executável. Devolve {exe, sha256, build, known, code_match, bad_pages, warning};
    BuilderError se não serve. `ref_pages`: hashes por página do código de referência (SDK)."""
    if not os.path.exists(path):
        raise BuilderError(f"não existe: {path}")
    exe = find_clean_exe(path)
    if not exe:
        raise BuilderError(
            f"não achei {CLEAN_EXE} em {path}. O builder precisa do executável do jogo sem a "
            "camada de proteção; este projeto não distribui a ferramenta que o produz.")
    if rc.is_lfs_pointer(exe):
        raise BuilderError(f"{exe} é um ponteiro do Git LFS, não o executável.")
    sha = rc.sha256_file(exe)
    known = rc.load_known_builds()
    build = next((b for b in known if b["sha256"].lower() == sha.lower()), None)
    if build is not None:
        if not build.get("liftable"):
            raise BuilderError(
                f"{exe} é a versão '{build['name']}', que ainda tem camada de proteção: o tradutor "
                "só aceita o executável sem proteção.")
        return {"exe": exe, "sha256": sha, "build": build["name"], "known": True, "code_match": 1.0,
                "bad_pages": [], "warning": None}
    # Arquivo diferente, mas talvez o mesmo código: cada um faz o seu despejo e os cabeçalhos,
    # imports e .data mudam. O que decide se as sementes valem é o código (code_identity.py).
    import code_identity
    try:
        csha = code_identity.code_sha256(exe)
    except Exception:
        csha = None
    build = next((b for b in known if csha and b.get("code_sha256", "").lower() == csha), None)
    if build is not None:
        return {"exe": exe, "sha256": sha, "build": build["name"], "known": True, "code_match": 1.0,
                "bad_pages": [],
                "warning": "Arquivo diferente do de referência, mas o código do jogo é o mesmo: segue normal."}
    match, bad = 0.0, []
    if ref_pages:
        try:
            r = code_identity.compare(exe, ref_pages)
            match, bad = r["fraction"], r["bad"]
        except Exception:
            pass
    # Executável que não é o de referência: não se recusa pelo SHA-256. O que decide é o
    # mesmo portão de sempre (recon): código ainda empacotado/criptografado não é traduzido.
    import recon
    try:
        r = recon.analyze(exe, rc.load_known_builds())
    except Exception as e:  # PE inválido, arquivo truncado...
        raise BuilderError(f"{exe} não parece um executável do jogo ({e}).")
    if not r["liftable"]:
        raise BuilderError(
            f"{exe} ainda tem camada de proteção ({', '.join(r['layers']) or 'não identificada'}): "
            "o tradutor só aceita código sem proteção.")
    if match >= code_identity.MIN_MATCH:
        return {"exe": exe, "sha256": sha, "build": "quase-referência", "known": True,
                "code_match": match, "bad_pages": bad,
                "warning": f"Código {match * 100:.2f}% igual ao de referência ({len(bad)} páginas "
                           "diferentes): as entradas conhecidas dessas páginas ficam de fora."}
    return {"exe": exe, "sha256": sha, "build": "desconhecida", "known": False,
            "code_match": match, "bad_pages": bad,
            "warning": f"Executável diferente do de referência (SHA-256 {sha[:12]}..., código "
                       f"{match * 100:.1f}% igual). Segue sem garantia: o jogo pode abortar com o "
                       "endereço de uma função que não existe nesta versão. O projeto não verifica "
                       "a origem do arquivo."}


def check_out_zip(out_zip, exe_path=None):
    """O zip é um arquivo novo: não pode ser uma pasta, nem ficar onde estaria sobre o executável."""
    out = os.path.abspath(out_zip)
    if os.path.isdir(out):
        raise BuilderError(f"{out_zip} é uma pasta; informe o nome do .zip.")
    if exe_path and os.path.isfile(exe_path) and _real(out) == _real(exe_path):
        raise BuilderError("o zip não pode ter o mesmo caminho do executável.")
    parent = os.path.dirname(out) or "."
    if not os.path.isdir(parent):
        raise BuilderError(f"a pasta {parent} não existe.")
    return out


# ---------------------------------------------------------------- SDK

def load_sdk(sdk_dir):
    meta_path = os.path.join(sdk_dir, "sdk.json")
    if not os.path.isfile(meta_path):
        raise BuilderError(f"{sdk_dir} não é um SDK (falta sdk.json).")
    with open(meta_path, encoding="utf-8") as f:
        meta = json.load(f)
    if meta.get("sdk_version") != SDK_VERSION:
        raise BuilderError(f"SDK versão {meta.get('sdk_version')}; este builder espera {SDK_VERSION}.")
    meta["_dir"] = os.path.abspath(sdk_dir)
    return meta


def sdk_compiler(sdk):
    tc = sdk.get("toolchain")
    if tc:
        cc = os.path.join(sdk["_dir"], tc["cc"])
        if not os.path.isfile(cc):
            raise BuilderError(f"compilador do SDK não encontrado: {cc}")
        return cc, os.path.join(sdk["_dir"], tc["sysroot"])
    cc = shutil.which(sdk["cc"])
    if not cc:
        raise BuilderError(f"o SDK pede o compilador '{sdk['cc']}', que não está instalado.")
    return cc, ""


def load_ref_pages(sdk):
    """Hashes por página do código de referência, se o SDK os traz (make_sdk.py --exe)."""
    rel = sdk.get("code_pages")
    if not rel:
        return None
    import code_identity
    try:
        return code_identity.load_pages(os.path.join(sdk["_dir"], rel))
    except (OSError, ValueError):
        return None


def seeds_for(seeds, bad_pages, work):
    """As sementes que valem para este executável: tira as das páginas de código diferentes."""
    if not bad_pages:
        return seeds
    import code_identity
    with open(seeds, encoding="utf-8") as f:
        lines = f.read().splitlines()
    out = os.path.join(work, "catalog_seeds.filtradas.txt")
    with open(out, "w", encoding="utf-8") as f:
        f.write("\n".join(code_identity.filter_seeds(lines, bad_pages)) + "\n")
    return out


def prune_dead(catalog, dead):
    """Deixa o catálogo igual ao da versão testada: sem os alias que nada alcança (cópias de pedaços de outras funções,
    quase metade do código compilado). Linhas "0xENDEREÇO": sai; "0xENDEREÇO 0xFIM start|alias 0|1": limite e tipo
    certos. As duas coisas andam juntas: com outros limites uma função desviaria para um pedaço removido e o jogo
    fecharia ali. Por isso só vale para o executável de referência inteiro, e recusa se algo da lista não existir."""
    out, fix = set(), {}
    with open(dead, encoding="utf-8") as f:
        for ln in f:
            t = ln.split()
            if not t or t[0].startswith("#"):
                continue
            if len(t) == 1:
                out.add(int(t[0], 16))
            else:
                fix[int(t[0], 16)] = (int(t[1], 16), t[2], t[3] == "1")
    with open(catalog, encoding="utf-8") as f:
        cat = json.load(f)
    missing = (out | set(fix)) - {f["address"] for f in cat["functions"]}
    if missing:
        raise BuilderError(f"o catálogo não bate com o de referência ({len(missing)} endereços, ex.: 0x{min(missing):08X}).")
    keep = [f for f in cat["functions"] if f["address"] not in out]
    for f in keep:
        if f["address"] in fix:
            f["end"], f["entry_kind"], f["is_thunk"] = fix[f["address"]]
            f["size"] = f["end"] - f["address"]
    n = len(cat["functions"]) - len(keep)
    cat["functions"], cat["pruned_aliases"] = keep, n
    with open(catalog + ".part", "w", encoding="utf-8") as f:
        json.dump(cat, f)
    os.replace(catalog + ".part", catalog)
    return n


def check_sdk(sdk_dir):
    """Lista (nome, ok, detalhe). Roda o compilador do SDK para ver se ele abre."""
    try:
        sdk = load_sdk(sdk_dir)
    except BuilderError as e:
        return [("sdk", False, str(e))] + check_sdk_meta(None)
    return check_sdk_meta(sdk)


def check_sdk_meta(sdk):
    """Como check_sdk, sobre um SDK já carregado (o celular troca o compilador do sdk.json)."""
    items = []
    try:
        if sdk is None:
            raise BuilderError("")
        items.append(("sdk", True, f"{sdk['target']}"))
        cc, _ = sdk_compiler(sdk)
        r = subprocess.run([cc, "--version"], capture_output=True, text=True, timeout=60)
        items.append(("compilador", r.returncode == 0, (r.stdout or r.stderr).splitlines()[0]
                      if r.returncode == 0 else "não executa"))
        if sdk.get("toolchain"):    # o ligador é um programa à parte: falta de DLL só aparece ao ligar
            lld = os.path.join(os.path.dirname(cc), "ld.lld" + (".exe" if os.name == "nt" else ""))
            r = subprocess.run([lld, "--version"], capture_output=True, text=True, timeout=60)
            items.append(("ligador", r.returncode == 0, (r.stdout or r.stderr).strip().splitlines()[0]
                          if r.returncode == 0 else f"não executa (código {hex(r.returncode & 0xffffffff)})"))
    except (BuilderError, OSError, subprocess.SubprocessError) as e:
        if str(e):
            items.append(("sdk", False, str(e)))
    cpu_h = os.path.join(rc.PCRECOMP, "runtime", "recomp32_cpu", "cpu.h")
    items.append(("lifter:cpu.h", os.path.isfile(cpu_h),
                  "ok" if os.path.isfile(cpu_h) else "falta (sem ele o lifter desliga a análise de flags em silêncio)"))
    for mod in ("capstone", "pefile"):
        try:
            __import__(mod)
            items.append((f"python:{mod}", True, "ok"))
        except ImportError:
            items.append((f"python:{mod}", False, "pip install -r scripts/requirements.txt"))
    return items


def find_sdk(source_root=None):
    """Procura o SDK ao lado do executável do launcher, depois na árvore do repositório."""
    cands = [os.environ.get("RE5_SDK")]
    base = os.path.dirname(sys.executable) if getattr(sys, "frozen", False) else (source_root or rc.REPO)
    cands += [os.path.join(base, "sdk", "android-arm64"), os.path.join(base, "sdk"),
              os.path.join(rc.REPO, "build", "sdk-out", "android-arm64")]
    return next((c for c in cands if c and os.path.isfile(os.path.join(c, "sdk.json"))), None)


# ---------------------------------------------------------------- execução

# ---------------------------------------------------------------- núcleos e memória

def worker_count(cores=None):
    """Quantos processos em paralelo: quad-core usa todos menos 2; de octa-core para cima, todos menos 1
    (sobra CPU para o sistema e para a própria janela). Nunca menos de 1."""
    n = cores or os.cpu_count() or 4
    return max(1, n - 2) if n <= 4 else n - 1


def available_ram():
    """Bytes de RAM livres, ou None se não der para saber."""
    try:
        if os.name == "nt":
            import ctypes

            class MEMORYSTATUSEX(ctypes.Structure):
                _fields_ = [("dwLength", ctypes.c_ulong), ("dwMemoryLoad", ctypes.c_ulong),
                            ("ullTotalPhys", ctypes.c_ulonglong), ("ullAvailPhys", ctypes.c_ulonglong),
                            ("ullTotalPageFile", ctypes.c_ulonglong), ("ullAvailPageFile", ctypes.c_ulonglong),
                            ("ullTotalVirtual", ctypes.c_ulonglong), ("ullAvailVirtual", ctypes.c_ulonglong),
                            ("sullAvailExtendedVirtual", ctypes.c_ulonglong)]
            st = MEMORYSTATUSEX()
            st.dwLength = ctypes.sizeof(MEMORYSTATUSEX)
            ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(st))
            return int(st.ullAvailPhys)
        return os.sysconf("SC_AVPHYS_PAGES") * os.sysconf("SC_PAGE_SIZE")
    except (OSError, ValueError, AttributeError):
        return None


def pick_jobs(per_job_mb, cores=None, limit=None, ram=None):
    """Processos em paralelo para um passo que gasta ~per_job_mb cada: a regra de núcleos, limitada pelo que cabe
    em 80% da RAM livre (compilar com todos os núcleos já derrubou o compilador por falta de memória)."""
    w = worker_count(cores)
    if limit:
        w = min(w, limit)
    ram = available_ram() if ram is None else ram
    if ram:
        w = min(w, max(1, int(ram * 0.8 // (per_job_mb * 2 ** 20))))
    return max(1, w)


# Consumo medido por processo (ver docs/STATUS.md): tradução e compilação de uma janela de 64 KiB de código x86.
LIFT_MB_PER_PROC = 300     # pico medido: 144-219 MB por processo (4 fatias)
CC_MB_PER_PROC = 1000


class Runner:
    """Roda comandos mandando cada linha para `log`; `cancel()` verdadeiro mata tudo."""

    def __init__(self, log=print, cancel=lambda: False):
        self.log, self.cancel = log, cancel
        self._procs, self._lock = set(), threading.Lock()

    def kill_all(self):
        with self._lock:
            for p in list(self._procs):
                try:
                    p.kill()
                except OSError:
                    pass

    def run(self, cmd, cwd=None, env=None, quiet=False):
        if not quiet:
            self.log("$ " + " ".join(str(c) for c in cmd[:6]) + (" ..." if len(cmd) > 6 else ""))
        if self.cancel():
            raise BuilderError("cancelado pelo usuário.")
        p = subprocess.Popen(cmd, cwd=cwd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             text=True, encoding="utf-8", errors="replace",
                             creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        with self._lock:
            self._procs.add(p)
        out = []
        try:
            for line in p.stdout:
                line = line.rstrip()
                out.append(line)
                if not quiet:
                    self.log(line)
                if self.cancel():
                    p.kill()
                    raise BuilderError("cancelado pelo usuário.")
        finally:
            p.stdout.close()
            code = p.wait()
            with self._lock:
                self._procs.discard(p)
        if code != 0:
            tail = "\n".join(out[-8:])
            raise BuilderError(f"falhou (código {code}): {os.path.basename(str(cmd[0]))}\n{tail}")


def script_cmd(name):
    """Comando para rodar um script do pipeline: Python normal, ou o próprio executável do
    launcher (congelado), que sabe executar os scripts embutidos com --script."""
    if getattr(sys, "frozen", False):      # o exe da janela não tem console: o de console roda os scripts
        return [os.path.join(os.path.dirname(sys.executable), "re5-pipeline.exe"), "--script", name]
    return [sys.executable, "-u", os.path.join(rc.REPO, "scripts", name)]


def lift_game(base_cmd, jobs, run, env, progress, log):
    """Traduz o catálogo. Com jobs > 1, em fatias: N processos, cada um com as janelas de posição I, I+N, ...
    (run_lift.py --shard I/N) e depois a junção (--merge N), que dá a mesma saída da tradução sequencial."""
    if jobs <= 1:
        run.run(base_cmd, env=env)
        return
    log(f"Traduzindo em {jobs} processos...")
    done, lock = [0], threading.Lock()

    def one(i):
        run.run([*base_cmd, "--shard", f"{i}/{jobs}"], env=env, quiet=True)
        with lock:
            done[0] += 1
            progress(done[0] / (jobs + 1))

    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as ex:
        futs = [ex.submit(one, i) for i in range(jobs)]
        try:
            for f in futs:
                f.result()
        except BaseException:
            run.kill_all()
            for f in futs:
                f.cancel()
            raise
    log("Juntando as fatias...")
    run.run([*base_cmd, "--merge", str(jobs)], env=env)


def compile_game(sdk, gensrc, objdir, jobs, run, progress, resume=False):
    """Compila cada re5_*.c do código traduzido em paralelo. Devolve a lista de objetos.
    Cada objeto nasce como .o.part e só vira .o inteiro; com `resume`, os .o prontos ficam."""
    cc, sysroot = sdk_compiler(sdk)
    sdkdir = sdk["_dir"].replace("\\", "/")
    flags = [f.replace("{SYSROOT}", sysroot.replace("\\", "/")) for f in sdk["cc_flags"]]
    incs = [f"-I{sdkdir}/{p}" for p in sdk["include"]] + [f"-I{gensrc}"]
    srcs = sorted(f for f in os.listdir(gensrc) if f.startswith("re5_") and f.endswith(".c"))
    if not srcs:
        raise BuilderError("a tradução não gerou nenhum .c.")
    os.makedirs(objdir, exist_ok=True)
    done, lock = [0], threading.Lock()

    def one(name):
        obj = os.path.join(objdir, name[:-2] + ".o")
        if not (resume and os.path.isfile(obj)):
            part = obj + ".part"
            run.run([cc, *flags, *incs, "-c", os.path.join(gensrc, name), "-o", part], quiet=True)
            os.replace(part, obj)
        with lock:
            done[0] += 1
            progress(done[0], len(srcs))
        return obj

    objs = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as ex:
        futs = [ex.submit(one, s) for s in srcs]
        try:
            for f in futs:
                objs.append(f.result())
        except BaseException:
            run.kill_all()
            for f in futs:
                f.cancel()
            raise
    return objs


def link_game(sdk, objs, out_file, work, run):
    cc, sysroot = sdk_compiler(sdk)
    sdkdir = sdk["_dir"].replace("\\", "/")
    rsp = os.path.join(work, "game_objects.rsp")
    with open(rsp, "w", encoding="utf-8") as f:
        f.write("\n".join('"' + o.replace("\\", "/") + '"' for o in objs))
    cmd = [cc]
    for t in sdk["link"]:
        if t == "{GAME_OBJECTS}":
            cmd.append("@" + rsp)
            continue
        t = t.replace("{SDK}", sdkdir).replace("{SYSROOT}", sysroot.replace("\\", "/"))
        t = t.replace("{GAME_OBJECTS}", "@" + rsp)
        cmd.append(t)
    cmd += ["-o", out_file]
    run.run(cmd)
    tc = sdk.get("toolchain")
    if tc and tc.get("strip") and os.path.isfile(os.path.join(sdk["_dir"], tc["strip"])):
        run.run([os.path.join(sdk["_dir"], tc["strip"]), "--strip-debug", out_file], quiet=True)


# ---------------------------------------------------------------- empacotamento

def make_code_pack(out_zip, info, so_file, sdk, log=print, cancel=lambda: False):
    """Grava o zip do código: re5pack/{manifest.json, libre5.so} e o executável de que ele veio.
    Comprimido (código e exe comprimem bem): fica na casa de dezenas de MB."""
    part = out_zip + ".part"
    manifest = {
        "format": PACK_FORMAT,
        "abi": PACK_ABI,
        "release": PACK_RELEASE,
        "created": time.strftime("%Y-%m-%dT%H:%M:%S"),
        "target": sdk["target"],
        "exe": CLEAN_EXE,
        "exe_sha256": info["sha256"],
        "exe_known_build": info["known"],
        "lib": f"{PACK_DIR}/libre5.so",
        "lib_sha256": rc.sha256_file(so_file),
        "lib_size": os.path.getsize(so_file),
        "sdk_version": sdk["sdk_version"],
    }
    try:
        with zipfile.ZipFile(part, "w", zipfile.ZIP_DEFLATED, compresslevel=6, allowZip64=True) as zf:
            zf.writestr(f"{PACK_DIR}/manifest.json", json.dumps(manifest, indent=2))
            if cancel():
                raise BuilderError("cancelado pelo usuário.")
            zf.write(so_file, manifest["lib"])
            if cancel():
                raise BuilderError("cancelado pelo usuário.")
            zf.write(info["exe"], CLEAN_EXE)
        os.replace(part, out_zip)
    finally:
        if os.path.exists(part):
            os.remove(part)
    return manifest


# ---------------------------------------------------------------- cache do catálogo

def default_cache_dir():
    d = data_root()
    if d:
        return os.path.join(d, "cache")          # caches sob {data}/cache: o launcher os deixa fora dos backups
    return os.path.join(os.path.dirname(default_work_dir()), "cache")


def catalog_cache_key(info, sdk):
    """O catálogo só depende do exe, das sementes e do código que o gera: mesma chave, mesmo catálogo."""
    h = hashlib.sha256(info["sha256"].encode())
    h.update(b"known" if info["known"] else b"unknown")
    seeds = os.path.join(sdk["_dir"], sdk["catalog_seeds"]) if sdk.get("catalog_seeds") else None
    if seeds and os.path.isfile(seeds) and info["known"]:
        h.update(rc.sha256_file(seeds).encode())
    dead = os.path.join(sdk["_dir"], sdk["catalog_dead"]) if sdk.get("catalog_dead") else None
    if dead and os.path.isfile(dead) and info["known"]:
        h.update(rc.sha256_file(dead).encode())
    pc = rc.PCRECOMP
    for p in (os.path.join(rc.REPO, "scripts", "run_lift.py"),
              os.path.join(pc, "tools", "disasm", "disasm32.py"), os.path.join(pc, "tools", "pe", "pe_analyze.py")):
        if os.path.isfile(p):
            h.update(rc.sha256_file(p).encode())
    return h.hexdigest()[:24]


def remove_cache():
    """Apaga o cache do catálogo (6-7 MB por exe)."""
    d = default_cache_dir()
    if not os.path.isdir(d):
        return False
    for n in os.listdir(d):
        if n.startswith("catalog-") and n.endswith(".json"):
            os.remove(os.path.join(d, n))
    return True


# ---------------------------------------------------------------- o pipeline

def translate(info, sdk, w, run, log=print, progress=lambda step, frac: None, jobs=None, resume=False,
              cache_dir=None):
    """Catálogo, lift, compilação e ligação. Devolve o caminho da libre5.so (na pasta w).
    `resume`: aproveita o que uma rodada interrompida deixou pronto (no celular o sistema pode matar o
    processo no meio, e recomeçar do zero custaria horas)."""
    catalog = os.path.join(w, "catalog.json")
    gensrc = os.path.join(w, "src")
    objdir = os.path.join(w, "obj")
    so_file = os.path.join(w, PACK_DIR + "_libre5.so")
    env = dict(os.environ, PYTHONIOENCODING="utf-8", PYTHONUNBUFFERED="1")
    done_cat = os.path.join(w, "catalogo.ok")
    done_lift = os.path.join(w, "lift.ok")
    progress("catalogo", 0.0)
    if resume and os.path.isfile(done_cat) and os.path.isfile(catalog):
        log("== 1/5 Catálogo: já feito numa rodada anterior ==")
    else:
        log(f"== 1/5 Catálogo de funções ({info['build']}) ==")
        cache = os.path.join(cache_dir or default_cache_dir(), f"catalog-{catalog_cache_key(info, sdk)}.json")
        if os.path.isfile(cache):
            log("Catálogo já gerado antes para este executável: reaproveitado (\"Apagar temporários\" o remove).")
            shutil.copy2(cache, catalog)
        else:
            base = [*script_cmd("run_lift.py"), "catalog", "--exe", info["exe"], "--out", catalog]
            run.run(base, env=env)
            seeds = os.path.join(sdk["_dir"], sdk["catalog_seeds"]) if sdk.get("catalog_seeds") else None
            if seeds and os.path.isfile(seeds) and info["known"]:
                log("Acrescentando as entradas conhecidas da versão de referência...")
                run.run([*base, "--add-seeds", seeds_for(seeds, info.get("bad_pages"), w)], env=env)
                run.run([*base, "--fix-labels"], env=env)
                if sdk.get("catalog_dead") and not info.get("bad_pages"):
                    n = prune_dead(catalog, os.path.join(sdk["_dir"], sdk["catalog_dead"]))
                    log(f"Cópias que nada usa tiradas do catálogo: {n}.")
            elif not info["known"]:
                log("[aviso] versão desconhecida: sem as entradas extras da versão de referência.")
            try:
                os.makedirs(os.path.dirname(cache), exist_ok=True)
                shutil.copy2(catalog, cache)
            except OSError as e:
                log(f"[aviso] não consegui guardar o catálogo para a próxima vez: {e}")
        _touch(done_cat)
    progress("lift", 0.0)
    if resume and os.path.isfile(done_lift):
        log("== 2/5 Tradução: já feita numa rodada anterior ==")
    else:
        log("== 2/5 Decompilação do executável (x86 -> C) ==")
        lift = [*script_cmd("run_lift.py"), "lift", "--exe", info["exe"], "--catalog", catalog, "--out", gensrc]
        if sdk.get("catalog_switches") and info["known"] and not info.get("bad_pages"):
            # alvos exatos de cada switch: sem isso o tradutor lê tabelas além do fim, e o código não é o testado
            lift += ["--switches", os.path.join(sdk["_dir"], sdk["catalog_switches"])]
        lift_jobs = min(jobs, pick_jobs(LIFT_MB_PER_PROC)) if jobs else pick_jobs(LIFT_MB_PER_PROC)
        try:
            lift_game(lift, lift_jobs, run, env, lambda f: progress("lift", f), log)
        except BuilderError:
            # run_lift sai com 1 se alguma função não traduziu (esperado, ver STATUS.md): vale o que
            # estiver no dispatch.
            if not os.path.isfile(os.path.join(gensrc, "re5_dispatch_table.c")):
                raise
            log("[aviso] algumas funções não traduziram (conhecido); o jogo aborta com o endereço "
                "se alguma for chamada.")
        _touch(done_lift)
    progress("compilar", 0.0)
    log("== 3/5 Compilando o jogo decompilado ==")
    j = min(jobs, pick_jobs(CC_MB_PER_PROC)) if jobs else pick_jobs(CC_MB_PER_PROC)
    log(f"Compilando com {j} processos (de {os.cpu_count() or '?'} núcleos).")
    objs = compile_game(sdk, gensrc, objdir, j, run, lambda d, t: progress("compilar", d / t), resume=resume)
    progress("ligar", 0.0)
    log("== 4/5 Ligando ao runtime ==")
    link_game(sdk, objs, so_file, w, run)
    return so_file


def _touch(path):
    with open(path, "w", encoding="utf-8") as f:
        f.write(time.strftime("%Y-%m-%dT%H:%M:%S"))


def build(exe_path, out_zip, sdk_dir, work_dir=None, keep_work=False, jobs=None,
          log=print, progress=lambda step, frac: None, cancel=lambda: False):
    """Traduz, compila e empacota o código. Devolve o manifesto do pacote."""
    sdk = load_sdk(sdk_dir)
    if not sdk["target"].startswith("android"):
        raise BuilderError("este builder monta o pacote do Android; o alvo do SDK é " + sdk["target"])
    bad = [f"{n}: {d}" for n, ok_, d in check_sdk(sdk_dir) if not ok_]
    if bad:
        raise BuilderError("o ambiente não está inteiro: " + "; ".join(bad))
    info = validate_exe(exe_path, load_ref_pages(sdk))
    if info["warning"]:
        log("[aviso] " + info["warning"])
    out_zip = check_out_zip(out_zip, info["exe"])
    work_dir = work_dir or default_work_dir()
    protect = os.path.dirname(os.path.abspath(info["exe"]))      # a pasta do executável pode ser a do jogo
    w = make_work_dir(work_dir, protect)
    if shutil.disk_usage(w).free < 4 * 2 ** 30:
        raise BuilderError("falta espaço para o trabalho da tradução (precisa de uns 4 GB livres).")
    if shutil.disk_usage(os.path.dirname(out_zip) or ".").free < 300 * 2 ** 20:
        raise BuilderError("falta espaço para o pacote (precisa de uns 300 MB livres).")

    run = Runner(log, cancel)
    ok = False
    t0 = time.time()
    try:
        so_file = translate(info, sdk, w, run, log, progress, jobs)
        progress("empacotar", 0.0)
        log("== 5/5 Montando o pacote ==")
        manifest = make_code_pack(out_zip, info, so_file, sdk, log, cancel)
        ok = True
        log(f"Pronto em {(time.time() - t0) / 60:.1f} min: {out_zip} "
            f"({os.path.getsize(out_zip) / 2**20:.0f} MB). No celular, abra o app e use "
            "\"Jogo decompilado\" para escolher este arquivo.")
        return manifest
    finally:
        progress("limpar", 0.0)
        if ok and not keep_work:
            log("Apagando os arquivos temporários da tradução...")
            try:
                remove_work_dir(w, protect)
            except BuilderError as e:
                log(f"[aviso] {e}")
        elif not ok:
            log(f"Falhou; a pasta de trabalho foi mantida para diagnóstico: {w}")


# ---------------------------------------------------------------- RecompLauncher: etapa de configuração

# Faixa de cada passo do build() na barra única do RecompLauncher ("progress <0..1> <texto>").
PREPARE_STEPS = {
    "catalogo": (0.00, 0.10, "Catalogando as funções do executável"),
    "lift": (0.10, 0.45, "Decompilando o executável (x86 -> C)"),
    "compilar": (0.45, 0.90, "Compilando o jogo decompilado"),
    "ligar": (0.90, 0.95, "Ligando ao runtime"),
    "empacotar": (0.95, 0.99, "Montando o pacote"),
    "limpar": (0.99, 1.00, "Apagando os temporários"),
}


def prepare_line(step, frac):
    """A linha de progresso do RecompLauncher para o passo `step` em `frac` (0..1 dentro do passo)."""
    lo, hi, text = PREPARE_STEPS.get(step, (0.0, 1.0, step))
    f = lo + (hi - lo) * max(0.0, min(1.0, frac))
    return f"progress {f:.3f} {text}"


def prepare_stamp(sdk, exe_sha):
    """O que identifica um jogo decompilado pronto: o SDK (runtime e versão) e o executável de origem."""
    meta = sdk if isinstance(sdk, dict) else load_sdk(sdk)
    return {"sdk_version": meta.get("sdk_version"), "sdk_commit": meta.get("commit", ""), "exe_sha256": exe_sha.lower()}


def prepare(game, out_zip, sdk_dir, keep_dir, jobs=None):
    """Etapa de configuração do RecompLauncher (prepare): sem janela, sem perguntas. Decompila o executável do jogador
    para `out_zip`, guarda uma cópia do executável em `keep_dir` (keeps_copy: as próximas versões refazem sem pedir a
    cópia) e grava `<out_zip>.build.json` só no fim. Já pronto com o mesmo SDK e o mesmo executável: "Already built".
    Executável errado: `wrong-input game <motivo>`. Devolve o código de saída."""
    kept = os.path.join(keep_dir, CLEAN_EXE)
    src = game or (kept if os.path.isfile(kept) else None)
    if not src:
        print(f"wrong-input game Escolha o {CLEAN_EXE} da sua cópia (ou a pasta que o tem).", flush=True)
        return 2
    try:
        info = validate_exe(src, load_ref_pages(load_sdk(sdk_dir)))
    except BuilderError as e:
        print(f"wrong-input game {e}", flush=True)
        return 2
    stamp_path = out_zip + ".build.json"
    want = prepare_stamp(sdk_dir, info["sha256"])
    try:
        with open(stamp_path, encoding="utf-8") as f:
            have = json.load(f)
    except (OSError, ValueError):
        have = None
    if have == want and os.path.isfile(out_zip):
        print("progress 1 Already built", flush=True)
        return 0
    if os.path.exists(stamp_path):
        os.remove(stamp_path)          # um build cortado no meio nunca parece pronto
    os.makedirs(keep_dir, exist_ok=True)
    if os.path.abspath(info["exe"]) != os.path.abspath(kept):
        shutil.copy2(info["exe"], kept)
    os.makedirs(os.path.dirname(os.path.abspath(out_zip)), exist_ok=True)
    last = [None]

    def progress(step, frac):
        line = prepare_line(step, frac)
        if line != last[0]:
            last[0] = line
            print(line, flush=True)

    build(kept, out_zip, sdk_dir, jobs=jobs, log=lambda m: print(m, flush=True), progress=progress)
    with open(stamp_path, "w", encoding="utf-8") as f:
        json.dump(want, f)
    print(f"progress 1 Pronto: {os.path.basename(out_zip)}. Copie-o para o celular e escolha-o no card \"Jogo decompilado\".",
          flush=True)
    return 0


# ---------------------------------------------------------------- CLI

def main():
    if len(sys.argv) > 2 and sys.argv[1] == "--script":      # executável congelado rodando um script
        import runpy
        for st in (sys.stdout, sys.stderr):    # congelado ignora PYTHONUNBUFFERED/PYTHONIOENCODING: linha a linha, em UTF-8
            try:
                st.reconfigure(line_buffering=True, encoding="utf-8", errors="replace")
            except (AttributeError, ValueError):
                pass
        name = sys.argv[2]
        sys.argv = [name] + sys.argv[3:]
        runpy.run_path(os.path.join(rc.REPO, "scripts", name), run_name="__main__")
        return 0
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    c = sub.add_parser("check")
    c.add_argument("--sdk")
    b = sub.add_parser("build")
    b.add_argument("--exe", required=True, help="re5dx9.clean.exe (ou a pasta que o tem)")
    b.add_argument("--sdk")
    b.add_argument("--out", required=True, help="o .zip do jogo decompilado a gerar")
    b.add_argument("--work-dir")
    b.add_argument("--keep-work", action="store_true")
    b.add_argument("--jobs", type=int)
    p = sub.add_parser("prepare", help="etapa de configuração do RecompLauncher (sem janela, linhas 'progress')")
    p.add_argument("--game", help="re5dx9.clean.exe (ou a pasta); sem ele, usa a cópia guardada em --keep-dir")
    p.add_argument("--out", help="o .zip a gerar (padrão: {data}/output/RE5-jogo-decompilado.zip)")
    p.add_argument("--keep-dir", help="onde guardar a cópia do executável (padrão: {data}/game)")
    p.add_argument("--sdk")
    p.add_argument("--jobs", type=int)
    cl = sub.add_parser("clean")
    cl.add_argument("--work-dir")
    cl.add_argument("--protect-dir", help="pasta que nunca deve ser tocada (a do jogo)")
    a = ap.parse_args()
    try:
        if a.cmd == "check":
            sdk = a.sdk or find_sdk()
            items = check_sdk(sdk) if sdk else [("sdk", False, "não achei o SDK (use --sdk)")]
            for n, ok, d in items:
                print(f"[{' ok ' if ok else 'FALTA'}] {n} - {d}")
            return 0 if all(ok for _n, ok, _d in items) else 1
        if a.cmd == "build":
            sdk = a.sdk or find_sdk()
            if not sdk:
                raise BuilderError("não achei o SDK (use --sdk).")
            build(a.exe, a.out, sdk, a.work_dir, a.keep_work, a.jobs)
            return 0
        if a.cmd == "prepare":
            sdk = a.sdk or find_sdk()
            if not sdk:
                raise BuilderError("não achei o SDK (use --sdk).")
            d = data_root()
            out = a.out or default_output_zip()
            keep = a.keep_dir or (os.path.join(d, "game") if d else None)
            if not out or not keep:
                raise BuilderError("fora do RecompLauncher, passe --out e --keep-dir.")
            return prepare(a.game, out, sdk, keep, a.jobs)
        if a.cmd == "clean":
            gone = remove_work_dir(a.work_dir or default_work_dir(), a.protect_dir)
            gone = remove_cache() or gone
            print("apagado." if gone else "nada a apagar.")
            return 0
    except BuilderError as e:
        print(f"[!] {e}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
