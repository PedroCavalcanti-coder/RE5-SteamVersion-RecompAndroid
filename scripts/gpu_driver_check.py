#!/usr/bin/env python3
"""Confere no PC um pacote de driver Vulkan (.zip do AdrenoTools) antes de levá-lo ao celular.

Aplica as mesmas regras do app (android/.../DriverPackage.java): meta.json com libraryName .so seguro,
minApi <= Android do aparelho, a lib principal no pacote, ELF ARM64 de 64 bits do tipo .so e com o
módulo HAL "HMI" (sem ele o hw_get_module do Android não abre o driver). Não roda o driver: só o
Adreno prova isso (docs/INTEGRACAO_DRIVERS_GPU.md).

    python3 scripts/gpu_driver_check.py turnip_v24.zip [--sdk 35]

Código de saída: 0 = pacote aceitável; 1 = o app o recusaria; 2 = uso errado.
"""
import argparse
import json
import re
import struct
import sys
import zipfile

MAX_UNCOMPRESSED = 128 * 1024 * 1024
MAX_ENTRIES = 1024
LIB_NAME = re.compile(r"[A-Za-z0-9_.+-]+\.so")


class PackageError(Exception):
    pass


def parse_meta(text, sdk):
    try:
        obj = json.loads(text)
    except ValueError:
        raise PackageError("meta.json inválido")
    if not isinstance(obj, dict):
        raise PackageError("meta.json inválido")
    schema = obj.get("schemaVersion", 1)
    if schema != 1:
        raise PackageError("schemaVersion %r não suportado (só o 1)" % (schema,))
    lib = str(obj.get("libraryName", "")).strip()
    if not LIB_NAME.fullmatch(lib) or lib.startswith(".") or len(lib) > 120:
        raise PackageError("libraryName %r não é um nome .so válido" % lib)
    min_api = obj.get("minApi", 0)
    if not isinstance(min_api, int) or isinstance(min_api, bool):
        min_api = 0
    if min_api > sdk:
        raise PackageError("o driver exige Android API %d (o aparelho tem %d)" % (min_api, sdk))
    return {"name": str(obj.get("name", "")).strip() or lib, "driverVersion": str(obj.get("driverVersion", "")),
            "vendor": str(obj.get("vendor", "")), "minApi": min_api, "libraryName": lib}


def read_elf(data):
    """Devolve {'soname', 'needed', 'hmi'} ou levanta PackageError."""
    if len(data) < 64 or data[:4] != b"\x7fELF":
        raise PackageError("a biblioteca não é um arquivo .so válido")
    if data[4] != 2 or data[5] != 1 or struct.unpack_from("<H", data, 18)[0] != 183:
        raise PackageError("a biblioteca não é ARM64 de 64 bits")
    if struct.unpack_from("<H", data, 16)[0] != 3:
        raise PackageError("a biblioteca não é uma biblioteca compartilhada (ET_DYN)")
    phoff, = struct.unpack_from("<Q", data, 32)
    phentsize, phnum = struct.unpack_from("<HH", data, 54)
    no_hmi = PackageError("não é um driver Vulkan de Android: falta o módulo HAL 'HMI' "
                          "(pacotes de ICD do Winlator/Linux não servem)")
    if phentsize < 56 or not 0 < phnum <= 256 or phoff <= 0 or phoff + phentsize * phnum > len(data):
        raise no_hmi
    loads, dyn = [], None
    for i in range(phnum):
        p_type, _flags, off, vaddr, _paddr, filesz = struct.unpack_from("<IIQQQQ", data, phoff + i * phentsize)
        if p_type == 1:
            loads.append((vaddr, off, filesz))
        elif p_type == 2:
            dyn = (off, filesz)
    if not dyn or dyn[1] < 16 or dyn[0] + dyn[1] > len(data):
        raise no_hmi
    strtab = strsz = 0
    soname_off = -1
    needed = []
    for i in range(0, dyn[1] - 15, 16):
        tag, val = struct.unpack_from("<qQ", data, dyn[0] + i)
        if tag == 0:
            break
        if tag == 1:
            needed.append(val)
        elif tag == 5:
            strtab = val
        elif tag == 10:
            strsz = val
        elif tag == 14:
            soname_off = val
    base = next((o + strtab - v for v, o, sz in loads if v <= strtab < v + sz), None)
    if not strtab or not strsz or base is None or base + strsz > len(data):
        raise no_hmi
    strs = data[base:base + strsz]

    def cstr(off):
        end = strs.find(b"\0", off)
        return strs[off:end if end >= 0 else len(strs)].decode("ascii", "replace")

    return {"soname": cstr(soname_off) if soname_off >= 0 else "", "needed": [cstr(o) for o in needed],
            "hmi": b"HMI" in strs.split(b"\0")}


def check_zip(path, sdk=35):
    """Devolve (meta, elf, avisos). Levanta PackageError (ou zipfile.BadZipFile) se o app recusaria o pacote."""
    with zipfile.ZipFile(path) as z:
        infos = [i for i in z.infolist() if not i.filename.startswith("__MACOSX")]
        if not infos or len(infos) > MAX_ENTRIES:
            raise PackageError("o .zip está vazio ou tem arquivos demais")
        if sum(i.file_size for i in infos) > MAX_UNCOMPRESSED:
            raise PackageError("o .zip passa de 128 MB descompactado")
        for i in infos:
            name = i.filename.replace("\\", "/")
            if name.startswith("/") or ".." in name.split("/"):
                raise PackageError("caminho inválido no .zip: %s" % i.filename)
        metas = [i for i in infos if i.filename.replace("\\", "/").split("/")[-1] == "meta.json"
                 and i.filename.count("/") <= 2 and not i.is_dir()]
        if not metas:
            raise PackageError("meta.json não encontrado no pacote")
        if len(metas) > 1:
            raise PackageError("mais de um meta.json: pacote ambíguo")
        prefix = metas[0].filename[:-len("meta.json")]
        meta = parse_meta(z.read(metas[0]).decode("utf-8", "replace"), sdk)
        try:
            lib = z.read(prefix + meta["libraryName"])
        except KeyError:
            raise PackageError("biblioteca do driver não encontrada no .zip: %s" % meta["libraryName"])
        elf = read_elf(lib)
        if not elf["hmi"]:
            raise PackageError("não é um driver Vulkan de Android: falta o módulo HAL 'HMI' "
                               "(pacotes de ICD do Winlator/Linux não servem)")
        names = {i.filename[len(prefix):] for i in infos if i.filename.startswith(prefix)}
        warns = ["dependência %s não está no pacote (se não for do sistema, o driver não abre)" % n
                 for n in elf["needed"] if n not in names and re.match(r"^(not|vk)[a-z0-9_]*\.so$", n)]
        return meta, elf, warns


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("zip")
    ap.add_argument("--sdk", type=int, default=35, help="Android API do aparelho (padrão 35)")
    args = ap.parse_args(argv)
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    try:
        meta, elf, warns = check_zip(args.zip, args.sdk)
    except (PackageError, zipfile.BadZipFile, OSError) as e:
        print("RECUSADO: %s" % e)
        return 1
    print("OK: %s %s (vendor %s, minApi %d), lib %s, soname %s" % (
        meta["name"], meta["driverVersion"], meta["vendor"] or "?", meta["minApi"], meta["libraryName"], elf["soname"] or "?"))
    for w in warns:
        print("aviso:", w)
    return 0


if __name__ == "__main__":
    sys.exit(main())
