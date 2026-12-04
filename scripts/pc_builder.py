#!/usr/bin/env python3
"""Núcleo do launcher de PC: traduz e compila o jogo e devolve o pacote pronto.

    python scripts/pc_builder.py build --game-dir D --sdk S --out pacote.zip [--mod PASTA ...]
    python scripts/pc_builder.py check --sdk S
    python scripts/pc_builder.py clean

O jogador dá a pasta do jogo (re5dx9.clean.exe + nativePC_MT) e, se quiser, pastas de mods.
O builder devolve UM zip com tudo: o jogo, os mods em mods/<nome>/ e o código traduzido já
compilado (re5pack/libre5.so). No celular basta pôr o zip: o launcher extrai e liga os mods.

Modelo legal (docs/PLANO_APP_ANDROID.md, seção 1): nada derivado do jogo é distribuído. O
código traduzido nasce aqui, na máquina de quem tem o jogo; o lixo da tradução (dezenas de
milhões de linhas de C, objetos, catálogo) é apagado ao fim. Os arquivos do jogador nunca são
alterados: o zip é um arquivo novo, fora da pasta do jogo.

O SDK (scripts/make_sdk.py) traz tudo que NÃO deriva do jogo já compilado, com o compilador.
Aqui só o código do jogo é compilado e ligado a ele; não há CMake, Ninja nem Python no PC
do jogador além do que vai dentro do executável do launcher.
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
GAME_DATA = "nativePC_MT"
PACK_DIR = "re5pack"
PACK_FORMAT = 1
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


def default_work_dir():
    base = os.environ.get("LOCALAPPDATA") or os.path.join(os.path.expanduser("~"), ".cache")
    return os.path.join(base, "re5-builder", "work")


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


# ---------------------------------------------------------------- o jogo e os mods do jogador

def find_clean_exe(game_dir):
    for name in (CLEAN_EXE, os.path.join("bin_input", CLEAN_EXE)):
        p = os.path.join(game_dir, name)
        if os.path.isfile(p):
            return p
    return None


def validate_game(game_dir):
    """Confere a pasta do jogo. Devolve {exe, sha256, build, game_data, known, warning}."""
    if not os.path.isdir(game_dir):
        raise BuilderError(f"pasta do jogo não existe: {game_dir}")
    exe = find_clean_exe(game_dir)
    if not exe:
        raise BuilderError(
            f"não achei {CLEAN_EXE} em {game_dir}. O builder precisa do executável do jogo sem a "
            "camada de proteção; este projeto não distribui a ferramenta que o produz.")
    if rc.is_lfs_pointer(exe):
        raise BuilderError(f"{exe} é um ponteiro do Git LFS, não o executável.")
    data = os.path.join(game_dir, GAME_DATA)
    if not os.path.isdir(data):
        raise BuilderError(f"não achei a pasta {GAME_DATA} em {game_dir}: o jogo está incompleto.")
    sha = rc.sha256_file(exe)
    build = next((b for b in rc.load_known_builds() if b["sha256"].lower() == sha.lower()), None)
    if build is not None:
        if not build.get("liftable"):
            raise BuilderError(
                f"{exe} é a versão '{build['name']}', que ainda tem camada de proteção: o tradutor "
                "só aceita o executável sem proteção.")
        return {"exe": exe, "sha256": sha, "build": build["name"], "game_data": data,
                "known": True, "warning": None}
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
    return {"exe": exe, "sha256": sha, "build": "desconhecida", "game_data": data, "known": False,
            "warning": f"Executável diferente do de referência (SHA-256 {sha[:12]}...). Segue sem "
                       "garantia: o jogo pode abortar com o endereço de uma função que não existe "
                       "nesta versão. O projeto não verifica a origem do arquivo."}


def validate_mod(path):
    """Um mod é uma pasta com nativePC_MT/ dentro (mods/<nome>/nativePC_MT/...)."""
    if not os.path.isdir(path):
        raise BuilderError(f"mod não é uma pasta: {path}")
    if not os.path.isdir(os.path.join(path, GAME_DATA)):
        raise BuilderError(f"o mod {os.path.basename(os.path.normpath(path))} não tem a pasta "
                           f"{GAME_DATA} dentro: cada mod imita a pasta do jogo.")
    name = os.path.basename(os.path.normpath(path))
    if not name or any(c in name for c in '\\/:*?"<>|;'):
        raise BuilderError(f"nome de mod inválido: {name!r} (sem ; nem caracteres de caminho).")
    return name


def check_out_zip(out_zip, game_dir, mods=()):
    """O zip é um arquivo novo; nunca dentro do jogo (entraria no próprio pacote) nem sobre ele."""
    out = os.path.abspath(out_zip)
    if os.path.isdir(out):
        raise BuilderError(f"{out_zip} é uma pasta; informe o nome do .zip.")
    for d in (game_dir, *mods):
        if _inside(out, d):
            raise BuilderError(f"o zip não pode ficar dentro de {d}.")
    parent = os.path.dirname(out) or "."
    if not os.path.isdir(parent):
        raise BuilderError(f"a pasta {parent} não existe.")
    return out


def tree_size(path):
    total = 0
    for r, _d, fs in os.walk(path):
        for n in fs:
            try:
                total += os.path.getsize(os.path.join(r, n))
            except OSError:
                pass
    return total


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


def check_sdk(sdk_dir):
    """Lista (nome, ok, detalhe). Roda o compilador do SDK para ver se ele abre."""
    items = []
    try:
        sdk = load_sdk(sdk_dir)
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


def compile_game(sdk, gensrc, objdir, jobs, run, progress):
    """Compila cada re5_*.c do código traduzido em paralelo. Devolve a lista de objetos."""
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
        run.run([cc, *flags, *incs, "-c", os.path.join(gensrc, name), "-o", obj], quiet=True)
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
    if tc and os.path.isfile(os.path.join(sdk["_dir"], tc["strip"])):
        run.run([os.path.join(sdk["_dir"], tc["strip"]), "--strip-debug", out_file], quiet=True)


# ---------------------------------------------------------------- empacotamento

def _zip_tree(zf, src, arc_prefix, done, total, progress, cancel):
    for root, _dirs, files in os.walk(src):
        for fn in sorted(files):
            p = os.path.join(root, fn)
            rel = os.path.relpath(p, src).replace("\\", "/")
            if cancel():
                raise BuilderError("cancelado pelo usuário.")
            zf.write(p, f"{arc_prefix}/{rel}" if arc_prefix else rel)
            done[0] += os.path.getsize(p)
            progress(done[0], total)


def make_pack(out_zip, info, mods, so_file, sdk, log, progress=lambda d, t: None, cancel=lambda: False):
    """Grava o zip do jogador: jogo + mods + re5pack/{manifest.json, libre5.so}. Sem compressão
    (os .arc do jogo já são comprimidos); zip64 porque passa de 4 GB."""
    part = out_zip + ".part"
    mod_names = [validate_mod(m) for m in mods]
    if len(set(n.lower() for n in mod_names)) != len(mod_names):
        raise BuilderError("dois mods com o mesmo nome.")
    total = tree_size(info["game_data"]) + os.path.getsize(info["exe"]) + os.path.getsize(so_file) \
        + sum(tree_size(m) for m in mods)
    done = [0]
    manifest = {
        "format": PACK_FORMAT,
        "created": time.strftime("%Y-%m-%dT%H:%M:%S"),
        "target": sdk["target"],
        "exe": CLEAN_EXE,
        "exe_sha256": info["sha256"],
        "exe_known_build": info["known"],
        "lib": f"{PACK_DIR}/libre5.so",
        "lib_sha256": rc.sha256_file(so_file),
        "lib_size": os.path.getsize(so_file),
        "sdk_version": sdk["sdk_version"],
        "mods": mod_names,                 # ordem de prioridade: o PRIMEIRO vence (RE5_MODS)
        "mods_priority": "first_wins",
    }
    try:
        with zipfile.ZipFile(part, "w", zipfile.ZIP_STORED, allowZip64=True) as zf:
            zf.writestr(f"{PACK_DIR}/manifest.json", json.dumps(manifest, indent=2))
            zf.write(so_file, manifest["lib"])
            done[0] += os.path.getsize(so_file)
            zf.write(info["exe"], CLEAN_EXE)
            done[0] += os.path.getsize(info["exe"])
            log("Copiando o jogo para o pacote...")
            _zip_tree(zf, info["game_data"], GAME_DATA, done, total, progress, cancel)
            for name, path in zip(mod_names, mods):
                log(f"Copiando o mod {name}...")
                _zip_tree(zf, path, f"mods/{name}", done, total, progress, cancel)
        os.replace(part, out_zip)
    finally:
        if os.path.exists(part):
            os.remove(part)
    return manifest


# ---------------------------------------------------------------- o pipeline

def build(game_dir, out_zip, sdk_dir, mods=(), work_dir=None, keep_work=False, jobs=None,
          log=print, progress=lambda step, frac: None, cancel=lambda: False):
    """Traduz, compila e empacota. Devolve o manifesto do pacote."""
    sdk = load_sdk(sdk_dir)
    if not sdk["target"].startswith("android"):
        raise BuilderError("este builder monta o pacote do Android; o alvo do SDK é " + sdk["target"])
    bad = [f"{n}: {d}" for n, ok_, d in check_sdk(sdk_dir) if not ok_]
    if bad:
        raise BuilderError("o ambiente não está inteiro: " + "; ".join(bad))
    info = validate_game(game_dir)
    if info["warning"]:
        log("[aviso] " + info["warning"])
    mods = [os.path.abspath(m) for m in mods]
    for m in mods:
        validate_mod(m)
    out_zip = check_out_zip(out_zip, game_dir, mods)
    work_dir = work_dir or default_work_dir()
    w = make_work_dir(work_dir, game_dir)
    # espaço: trabalho (~3 GB) na pasta de trabalho; o pacote ~ jogo + mods + 150 MB onde ele vai
    need_zip = tree_size(info["game_data"]) + sum(tree_size(m) for m in mods) + 300 * 2 ** 20
    free = shutil.disk_usage(os.path.dirname(out_zip) or ".").free
    if free < need_zip:
        raise BuilderError(f"falta espaço para o pacote: precisa de {need_zip / 2**30:.1f} GB, há "
                           f"{free / 2**30:.1f} GB livres em {os.path.dirname(out_zip)}.")
    if shutil.disk_usage(w).free < 4 * 2 ** 30:
        raise BuilderError("falta espaço para o trabalho da tradução (precisa de uns 4 GB livres).")

    run = Runner(log, cancel)
    catalog = os.path.join(w, "catalog.json")
    gensrc = os.path.join(w, "src")
    objdir = os.path.join(w, "obj")
    so_file = os.path.join(w, PACK_DIR + "_libre5.so")
    env = dict(os.environ, PYTHONIOENCODING="utf-8", PYTHONUNBUFFERED="1")
    ok = False
    t0 = time.time()
    try:
        progress("catalogo", 0.0)
        log(f"== 1/5 Catálogo de funções ({info['build']}) ==")
        base = [*script_cmd("run_lift.py"), "catalog", "--exe", info["exe"], "--out", catalog]
        run.run(base, env=env)
        seeds = os.path.join(sdk["_dir"], sdk["catalog_seeds"]) if sdk.get("catalog_seeds") else None
        if seeds and os.path.isfile(seeds) and info["known"]:
            log("Acrescentando as entradas conhecidas da versão de referência...")
            run.run([*base, "--add-seeds", seeds], env=env)
            run.run([*base, "--fix-labels"], env=env)
        elif not info["known"]:
            log("[aviso] versão desconhecida: sem as entradas extras da versão de referência.")
        progress("lift", 0.0)
        log("== 2/5 Tradução x86 -> C ==")
        lift = [*script_cmd("run_lift.py"), "lift", "--exe", info["exe"], "--catalog", catalog, "--out", gensrc]
        try:
            run.run(lift, env=env)
        except BuilderError:
            # run_lift sai com 1 se alguma função não traduziu (esperado, ver STATUS.md): vale o que
            # estiver no dispatch.
            if not os.path.isfile(os.path.join(gensrc, "re5_dispatch_table.c")):
                raise
            log("[aviso] algumas funções não traduziram (conhecido); o jogo aborta com o endereço "
                "se alguma for chamada.")
        progress("compilar", 0.0)
        log("== 3/5 Compilando o código do jogo ==")
        j = jobs or max(1, min(6, os.cpu_count() or 4))
        objs = compile_game(sdk, gensrc, objdir, j, run, lambda d, t: progress("compilar", d / t))
        progress("ligar", 0.0)
        log("== 4/5 Ligando ao runtime ==")
        link_game(sdk, objs, so_file, w, run)
        progress("empacotar", 0.0)
        log("== 5/5 Montando o pacote ==")
        manifest = make_pack(out_zip, info, mods, so_file, sdk, log,
                             lambda d, t: progress("empacotar", d / t), cancel)
        ok = True
        log(f"Pronto em {(time.time() - t0) / 60:.1f} min: {out_zip} "
            f"({os.path.getsize(out_zip) / 2**30:.2f} GB). Copie este arquivo para o celular.")
        return manifest
    finally:
        progress("limpar", 0.0)
        if ok and not keep_work:
            log("Apagando os arquivos temporários da tradução...")
            try:
                remove_work_dir(w, game_dir)
            except BuilderError as e:
                log(f"[aviso] {e}")
        elif not ok:
            log(f"Falhou; a pasta de trabalho foi mantida para diagnóstico: {w}")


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
    b.add_argument("--game-dir", required=True)
    b.add_argument("--sdk")
    b.add_argument("--out", required=True, help="o .zip a gerar")
    b.add_argument("--mod", action="append", default=[], help="pasta de um mod (repetível)")
    b.add_argument("--work-dir")
    b.add_argument("--keep-work", action="store_true")
    b.add_argument("--jobs", type=int)
    cl = sub.add_parser("clean")
    cl.add_argument("--work-dir")
    cl.add_argument("--game-dir")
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
            build(a.game_dir, a.out, sdk, a.mod, a.work_dir, a.keep_work, a.jobs)
            return 0
        if a.cmd == "clean":
            print("apagado." if remove_work_dir(a.work_dir or default_work_dir(), a.game_dir) else "nada a apagar.")
            return 0
    except BuilderError as e:
        print(f"[!] {e}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
