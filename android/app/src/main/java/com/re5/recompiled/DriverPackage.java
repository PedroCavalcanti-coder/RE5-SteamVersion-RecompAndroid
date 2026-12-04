package com.re5.recompiled;

import org.json.JSONException;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.RandomAccessFile;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.regex.Pattern;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * Pacote de driver Vulkan no formato AdrenoTools ("ADPKG": um .zip com {@code meta.json} e o
 * {@code .so} principal): leitura do meta.json, conferência do ELF, extração segura do .zip.
 *
 * Só Java puro e org.json, sem Context nem L.t: roda nos testes de JVM (app/src/test). Os erros
 * saem como {@link PackageException} com um código; quem mostra ao usuário (GpuDriverManager)
 * traduz o código para o texto do idioma do app.
 */
final class DriverPackage {
    private DriverPackage() {}

    static final long MAX_UNCOMPRESSED_BYTES = 128L * 1024L * 1024L;
    static final int MAX_ENTRIES = 1024;
    static final int MAX_META_BYTES = 1024 * 1024;
    private static final int MAX_STRTAB_BYTES = 16 * 1024 * 1024;
    private static final int MAX_DYNAMIC_BYTES = 256 * 1024;
    private static final Pattern LIB_NAME = Pattern.compile("[A-Za-z0-9_.+-]+\\.so");

    enum Err {
        ZIP_UNREADABLE, ZIP_TOO_MANY_ENTRIES, ZIP_TOO_BIG, ZIP_BAD_PATH, ZIP_IO,
        META_MISSING, META_AMBIGUOUS, META_TOO_BIG, META_INVALID, SCHEMA_UNSUPPORTED, LIB_NAME_INVALID,
        MIN_API, LIB_MISSING,
        ELF_NOT_ELF, ELF_NOT_ARM64, ELF_NOT_SO, ELF_NO_HMI,
    }

    static final class PackageException extends IOException {
        final Err err;
        /** Detalhe para o texto (nome da lib, API mínima...); pode ser null. */
        final String arg;

        PackageException(Err err, String arg) {
            super(err + (arg == null ? "" : ": " + arg));
            this.err = err;
            this.arg = arg;
        }
    }

    /** O que o meta.json declara (https://github.com/bylaws/libadrenotools, tools/ADPKG.md). */
    static final class Meta {
        final int schemaVersion;
        final String name;
        final String vendor;
        final String driverVersion;
        final String packageVersion;
        final String author;
        final String description;
        final int minApi;
        final String libraryName;

        Meta(int schemaVersion, String name, String vendor, String driverVersion, String packageVersion,
             String author, String description, int minApi, String libraryName) {
            this.schemaVersion = schemaVersion;
            this.name = name;
            this.vendor = vendor;
            this.driverVersion = driverVersion;
            this.packageVersion = packageVersion;
            this.author = author;
            this.description = description;
            this.minApi = minApi;
            this.libraryName = libraryName;
        }
    }

    // ------------------------------------------------------------------ meta.json

    static boolean isSafeLibraryName(String s) {
        return s != null && s.length() <= 120 && !s.startsWith(".") && LIB_NAME.matcher(s).matches();
    }

    /** Tira caracteres de controle e limita o tamanho (o texto vai para a tela de configurações). */
    static String clean(String s, int max) {
        if (s == null) return "";
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < s.length() && sb.length() < max; i++) {
            char c = s.charAt(i);
            sb.append(c < 0x20 || c == 0x7f ? ' ' : c);
        }
        return sb.toString().trim();
    }

    /**
     * Lê e valida o meta.json. {@code sdkInt} é o Build.VERSION.SDK_INT do aparelho (um parâmetro, para o teste).
     * Campos exigidos aqui: libraryName (um .so, sem pasta) e, se houver, minApi &lt;= sdkInt e schemaVersion 1.
     * Nome, autor, versão e descrição são só informativos.
     */
    static Meta parseMeta(String json, int sdkInt) throws PackageException {
        final JSONObject obj;
        try {
            obj = new JSONObject(json);
        } catch (JSONException e) {
            throw new PackageException(Err.META_INVALID, null);
        }
        int schema = obj.optInt("schemaVersion", 1);
        if (schema != 1) throw new PackageException(Err.SCHEMA_UNSUPPORTED, String.valueOf(schema));

        String lib = obj.optString("libraryName", "").trim();
        if (!isSafeLibraryName(lib)) throw new PackageException(Err.LIB_NAME_INVALID, clean(lib, 60));

        int minApi = obj.optInt("minApi", 0);
        if (minApi > sdkInt) throw new PackageException(Err.MIN_API, String.valueOf(minApi));

        String name = clean(obj.optString("name", ""), 120);
        if (name.isEmpty()) name = lib;
        return new Meta(schema, name, clean(obj.optString("vendor", ""), 40),
                clean(obj.optString("driverVersion", ""), 64), clean(obj.optString("packageVersion", ""), 64),
                clean(obj.optString("author", ""), 80), clean(obj.optString("description", ""), 400), minApi, lib);
    }

    // ------------------------------------------------------------------ ELF

    /** O que interessa do ELF do driver. */
    static final class ElfInfo {
        String soname = "";
        final List<String> needed = new ArrayList<>();
        /** Exporta o símbolo "HMI" (HAL_MODULE_INFO_SYM): sem ele o hw_get_module do Android não abre o driver. */
        boolean hasHmi;
    }

    /**
     * Confere que o arquivo é um .so ARM64 e lê o que dá para saber dele. Lança PackageException se não for ELF,
     * não for ARM64 de 64 bits, não for objeto compartilhado ou não tiver a seção dinâmica.
     */
    static ElfInfo readElf(File f) throws PackageException {
        try (RandomAccessFile raf = new RandomAccessFile(f, "r")) {
            byte[] eh = new byte[64];
            if (raf.length() < 64) throw new PackageException(Err.ELF_NOT_ELF, f.getName());
            raf.readFully(eh);
            if (eh[0] != 0x7f || eh[1] != 'E' || eh[2] != 'L' || eh[3] != 'F')
                throw new PackageException(Err.ELF_NOT_ELF, f.getName());
            ByteBuffer h = ByteBuffer.wrap(eh).order(ByteOrder.LITTLE_ENDIAN);
            if (eh[4] != 2 || eh[5] != 1 || (h.getShort(18) & 0xffff) != 183)   // ELFCLASS64, little-endian, EM_AARCH64
                throw new PackageException(Err.ELF_NOT_ARM64, f.getName());
            if ((h.getShort(16) & 0xffff) != 3)                                 // ET_DYN
                throw new PackageException(Err.ELF_NOT_SO, f.getName());

            long phoff = h.getLong(32);
            int phentsize = h.getShort(54) & 0xffff;
            int phnum = h.getShort(56) & 0xffff;
            if (phentsize < 56 || phnum == 0 || phnum > 256 || phoff <= 0 || phoff + (long) phentsize * phnum > raf.length())
                throw new PackageException(Err.ELF_NO_HMI, f.getName());
            byte[] pht = new byte[phentsize * phnum];
            raf.seek(phoff);
            raf.readFully(pht);
            ByteBuffer p = ByteBuffer.wrap(pht).order(ByteOrder.LITTLE_ENDIAN);

            long dynOff = -1, dynSize = 0;
            List<long[]> loads = new ArrayList<>();   // {vaddr, offset, filesz}
            for (int i = 0; i < phnum; i++) {
                int base = i * phentsize;
                int type = p.getInt(base);
                long off = p.getLong(base + 8), vaddr = p.getLong(base + 16), filesz = p.getLong(base + 32);
                if (type == 1) loads.add(new long[]{vaddr, off, filesz});
                else if (type == 2) { dynOff = off; dynSize = filesz; }
            }
            if (dynOff <= 0 || dynSize < 16 || dynSize > MAX_DYNAMIC_BYTES || dynOff + dynSize > raf.length())
                throw new PackageException(Err.ELF_NO_HMI, f.getName());
            byte[] dyn = new byte[(int) dynSize];
            raf.seek(dynOff);
            raf.readFully(dyn);
            ByteBuffer d = ByteBuffer.wrap(dyn).order(ByteOrder.LITTLE_ENDIAN);

            long strtab = 0, strsz = 0, sonameOff = -1;
            List<Long> neededOffs = new ArrayList<>();
            for (int i = 0; i + 16 <= dyn.length; i += 16) {
                long tag = d.getLong(i), val = d.getLong(i + 8);
                if (tag == 0) break;
                if (tag == 1) neededOffs.add(val);          // DT_NEEDED
                else if (tag == 5) strtab = val;            // DT_STRTAB
                else if (tag == 10) strsz = val;            // DT_STRSZ
                else if (tag == 14) sonameOff = val;        // DT_SONAME
            }
            long strFileOff = -1;
            for (long[] l : loads) {
                if (strtab >= l[0] && strtab < l[0] + l[2]) { strFileOff = l[1] + (strtab - l[0]); break; }
            }
            if (strtab == 0 || strsz <= 0 || strsz > MAX_STRTAB_BYTES || strFileOff < 0 || strFileOff + strsz > raf.length())
                throw new PackageException(Err.ELF_NO_HMI, f.getName());
            byte[] str = new byte[(int) strsz];
            raf.seek(strFileOff);
            raf.readFully(str);

            ElfInfo info = new ElfInfo();
            if (sonameOff >= 0) info.soname = cstr(str, sonameOff);
            for (long o : neededOffs) {
                String n = cstr(str, o);
                if (!n.isEmpty()) info.needed.add(n);
            }
            // O nome de cada símbolo exportado está na .dynstr: "HMI" tem de ser uma das entradas inteiras.
            int start = 0;
            for (int i = 0; i <= str.length; i++) {
                if (i == str.length || str[i] == 0) {
                    if (i - start == 3 && str[start] == 'H' && str[start + 1] == 'M' && str[start + 2] == 'I') {
                        info.hasHmi = true;
                        break;
                    }
                    start = i + 1;
                }
            }
            return info;
        } catch (PackageException e) {
            throw e;
        } catch (IOException e) {
            throw new PackageException(Err.ELF_NOT_ELF, f.getName());
        }
    }

    private static String cstr(byte[] b, long off) {
        if (off < 0 || off >= b.length) return "";
        int end = (int) off;
        while (end < b.length && b[end] != 0) end++;
        return new String(b, (int) off, end - (int) off, StandardCharsets.US_ASCII);
    }

    /** readElf + exige o símbolo HMI. */
    static ElfInfo requireDriverElf(File f) throws PackageException {
        ElfInfo info = readElf(f);
        if (!info.hasHmi) throw new PackageException(Err.ELF_NO_HMI, f.getName());
        return info;
    }

    // ------------------------------------------------------------------ .zip

    /** Extrai o .zip em {@code stage} (pasta nova e vazia), recusando caminhos fora dela e excesso de tamanho. */
    static void extractZip(InputStream raw, File stage) throws IOException {
        String stageCanonical = stage.getCanonicalPath();
        String stagePrefix = stageCanonical.endsWith(File.separator) ? stageCanonical : stageCanonical + File.separator;
        long totalBytes = 0;
        int entries = 0;
        byte[] buf = new byte[32 * 1024];
        try (ZipInputStream zis = new ZipInputStream(raw)) {
            ZipEntry entry;
            while ((entry = zis.getNextEntry()) != null) {
                if (++entries > MAX_ENTRIES) throw new PackageException(Err.ZIP_TOO_MANY_ENTRIES, null);
                String name = entry.getName();
                if (name == null || name.isEmpty()) continue;
                name = name.replace('\\', '/');
                if (name.startsWith("__MACOSX/") || name.equals("__MACOSX")) continue;

                File target = new File(stage, name);
                String canonical = target.getCanonicalPath();
                if (!canonical.equals(stageCanonical) && !canonical.startsWith(stagePrefix))
                    throw new PackageException(Err.ZIP_BAD_PATH, name);

                if (entry.isDirectory()) {
                    if (!target.isDirectory() && !target.mkdirs()) throw new PackageException(Err.ZIP_IO, name);
                    continue;
                }
                File parent = target.getParentFile();
                if (parent != null && !parent.isDirectory() && !parent.mkdirs()) throw new PackageException(Err.ZIP_IO, name);
                try (FileOutputStream fos = new FileOutputStream(target)) {
                    int n;
                    while ((n = zis.read(buf)) > 0) {
                        totalBytes += n;
                        if (totalBytes > MAX_UNCOMPRESSED_BYTES) throw new PackageException(Err.ZIP_TOO_BIG, null);
                        fos.write(buf, 0, n);
                    }
                }
            }
        } catch (java.util.zip.ZipException e) {
            throw new PackageException(Err.ZIP_UNREADABLE, null);
        }
        if (entries == 0) throw new PackageException(Err.ZIP_UNREADABLE, null);
    }

    /**
     * Acha a pasta do pacote (a que tem o meta.json) dentro da extração: na raiz ou em até 2 níveis de pastas
     * (zips feitos com uma pasta por fora). Mais de um meta.json é ambíguo; nenhum é erro.
     */
    static File findPackageRoot(File stage) throws PackageException {
        List<File> found = new ArrayList<>();
        collectMeta(stage, 0, found);
        if (found.isEmpty()) throw new PackageException(Err.META_MISSING, null);
        if (found.size() > 1) throw new PackageException(Err.META_AMBIGUOUS, null);
        return found.get(0).getParentFile();
    }

    private static void collectMeta(File dir, int depth, List<File> out) {
        File[] children = dir.listFiles();
        if (children == null) return;
        for (File c : children) {
            String n = c.getName();
            if (c.isFile() && n.equals("meta.json")) out.add(c);
            else if (c.isDirectory() && depth < 2 && !n.startsWith(".") && !n.equals("__MACOSX")) collectMeta(c, depth + 1, out);
        }
    }

    static String readUtf8(File f) throws IOException {
        if (f.length() > MAX_META_BYTES) throw new PackageException(Err.META_TOO_BIG, null);
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] buf = new byte[4096];
        try (InputStream in = new FileInputStream(f)) {
            int n;
            while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
        }
        return new String(out.toByteArray(), StandardCharsets.UTF_8);
    }

    /**
     * Valida uma pasta de pacote por inteiro: meta.json, a lib principal e o ELF dela. Devolve o meta.
     * (Usada na importação e, de novo, na listagem: um driver que deixou de ser válido some da lista.)
     */
    static Meta validateDir(File dir, int sdkInt) throws IOException {
        File metaFile = new File(dir, "meta.json");
        if (!metaFile.isFile()) throw new PackageException(Err.META_MISSING, null);
        Meta meta = parseMeta(readUtf8(metaFile), sdkInt);
        File lib = new File(dir, meta.libraryName);
        if (!lib.isFile()) throw new PackageException(Err.LIB_MISSING, meta.libraryName);
        requireDriverElf(lib);
        return meta;
    }

    // ------------------------------------------------------------------ nomes e arquivos

    /** Nome de pasta seguro e curto a partir do nome do driver. */
    static String slug(String hint) {
        StringBuilder sb = new StringBuilder();
        String h = hint == null ? "" : hint;
        for (int i = 0; i < h.length(); i++) {
            char c = h.charAt(i);
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-') {
                sb.append(c);
            } else if (sb.length() > 0 && sb.charAt(sb.length() - 1) != '-') {
                sb.append('-');
            }
        }
        String base = sb.toString().replaceAll("^[-.]+|-+$", "");
        if (base.isEmpty()) base = "driver";
        if (base.length() > 48) base = base.substring(0, 48).replaceAll("-+$", "");
        return base.toLowerCase(Locale.ROOT);
    }

    /** Um id de pasta livre em {@code root}: slug, slug-2, slug-3... */
    static String uniqueId(File root, String hint) {
        String base = slug(hint);
        String candidate = base;
        for (int n = 2; new File(root, candidate).exists() || candidate.startsWith("."); n++) candidate = base + "-" + n;
        return candidate;
    }

    static boolean isSafeSingleSegment(String s) {
        if (s == null || s.isEmpty() || s.startsWith(".")) return false;
        return s.indexOf('/') < 0 && s.indexOf('\\') < 0 && s.indexOf('\0') < 0;
    }

    static boolean deleteRecursive(File f) {
        if (f.isDirectory()) {
            File[] children = f.listFiles();
            if (children != null) for (File c : children) deleteRecursive(c);
        }
        return f.delete();
    }

    /**
     * Deixa os arquivos só de leitura: o Android 14+ recusa carregar código de um arquivo que o próprio app
     * ainda pode gravar, e um driver não deve mudar depois de validado. As pastas ficam graváveis (para apagar).
     */
    static void makeReadOnly(File f) {
        File[] children = f.listFiles();
        if (children != null) {
            for (File c : children) makeReadOnly(c);
        } else if (f.isFile()) {
            //noinspection ResultOfMethodCallIgnored
            f.setReadOnly();
        }
    }

    /** Move a pasta {@code from} para {@code to} (ou copia, se o sistema de arquivos não deixar renomear). */
    static void moveDir(File from, File to) throws IOException {
        if (from.renameTo(to)) return;
        copyRecursive(from, to);
        deleteRecursive(from);
    }

    private static void copyRecursive(File src, File dst) throws IOException {
        if (src.isDirectory()) {
            if (!dst.isDirectory() && !dst.mkdirs()) throw new PackageException(Err.ZIP_IO, dst.getName());
            File[] children = src.listFiles();
            if (children != null) for (File c : children) copyRecursive(c, new File(dst, c.getName()));
            return;
        }
        byte[] buf = new byte[32 * 1024];
        try (InputStream in = new FileInputStream(src); FileOutputStream out = new FileOutputStream(dst)) {
            int n;
            while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
        }
    }
}
