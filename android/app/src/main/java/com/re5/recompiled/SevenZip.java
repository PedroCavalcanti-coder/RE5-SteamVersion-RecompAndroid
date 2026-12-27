package com.re5.recompiled;

import org.apache.commons.compress.PasswordRequiredException;
import org.apache.commons.compress.archivers.sevenz.SevenZArchiveEntry;
import org.apache.commons.compress.archivers.sevenz.SevenZFile;

import java.io.BufferedOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/**
 * Extrai o jogo de um .7z, direto do arquivo (sem copiá-lo antes). Sem classes do Android: SevenZipTest.
 *
 * O 7-Zip comprime .exe e .dll com um filtro (BCJ2) que a biblioteca não lê. O jogo só precisa de nativePC_MT, então um desses
 * é pulado e contado em {@link Result#skipped}; se for um arquivo de dados, é erro.
 */
final class SevenZip {
    interface Sink {
        /** false cancela. */
        boolean progress(String name, int files, long done, long total);
    }

    static final class Result {
        int files;
        long bytes;
        final List<String> skipped = new ArrayList<>();
        boolean cancelled;
    }

    static final class NoSpace extends IOException {
        final long need;
        NoSpace(long need) { super("ENOSPC"); this.need = need; }
    }

    private static final int MEMORY_KIB = 384 << 10;   // dicionários maiores que isto não cabem na memória do app

    private SevenZip() {}

    static boolean isSevenZip(byte[] h, int n) {
        return n >= 4 && h[0] == '7' && h[1] == 'z' && (h[2] & 0xFF) == 0xBC && (h[3] & 0xFF) == 0xAF;
    }

    /** Lançada para senha: a mensagem para o jogador fica com quem chama. */
    static boolean needsPassword(Throwable e) { return e instanceof PasswordRequiredException; }

    private static SevenZFile open(File archive) throws IOException {
        return SevenZFile.builder().setFile(archive).setMaxMemoryLimitKb(MEMORY_KIB).get();
    }

    static Result extract(File archive, File target, long margin, Sink sink) throws IOException {
        Result r = new Result();
        String root = target.getCanonicalPath() + File.separator;
        try (SevenZFile z = open(archive)) {
            long total = 0, missing = 0;
            for (SevenZArchiveEntry e : z.getEntries()) {
                if (e.isDirectory() || !e.hasStream()) continue;
                total += e.getSize();
                File f = new File(target, e.getName());
                if (!(f.isFile() && f.length() == e.getSize())) missing += e.getSize();
            }
            if (target.getUsableSpace() < missing + margin) throw new NoSpace(missing + margin);
            byte[] buf = new byte[1 << 18];
            long seen = 0;
            SevenZArchiveEntry e;
            while ((e = z.getNextEntry()) != null) {
                String name = e.getName().replace('\\', '/');
                File out = new File(target, name);
                if (!out.getCanonicalPath().startsWith(root)) continue;   // "../": fora da pasta do jogo
                if (e.isDirectory()) { mkdirs(out); continue; }
                if (!sink.progress(name, r.files, seen, total)) { r.cancelled = true; return r; }
                long size = e.getSize();
                boolean small = size < (1 << 20) || name.contains("re5pack/");   // como no .zip: pequeno pode ter mudado com o mesmo tamanho
                if (!small && out.isFile() && out.length() == size) { r.files++; seen += size; continue; }
                mkdirs(out.getParentFile());
                File part = new File(out.getPath() + ".re5part");
                try {
                    long wrote = copy(z, e, part, buf, name, r.files, seen, total, sink);
                    if (wrote < 0) { r.cancelled = true; return r; }
                    if (wrote != size) throw new IOException(name + ": " + wrote + " de " + size + " bytes");
                    if (out.exists() && !out.delete()) throw new IOException("delete " + out);
                    if (!part.renameTo(out)) throw new IOException("rename " + out);
                } catch (IOException x) {
                    if (needsPassword(x) || !unsupported(x) || !optional(name)) throw x;
                    r.skipped.add(name);
                    seen += size;
                    continue;
                } finally {
                    if (part.exists() && !part.delete()) part.deleteOnExit();
                }
                r.files++;
                r.bytes += size;
                seen += size;
            }
            sink.progress("", r.files, total, total);
        }
        return r;
    }

    private static long copy(SevenZFile z, SevenZArchiveEntry e, File to, byte[] buf, String name, int files, long seen, long total, Sink sink)
            throws IOException {
        long n = 0, told = 0;
        try (InputStream in = z.getInputStream(e); OutputStream out = new BufferedOutputStream(new FileOutputStream(to), buf.length)) {
            int k;
            while ((k = in.read(buf)) > 0) {
                out.write(buf, 0, k);
                n += k;
                if (n - told >= (4 << 20)) {
                    told = n;
                    if (!sink.progress(name, files, seen + n, total)) return -1;
                }
            }
        }
        return n;
    }

    private static boolean unsupported(IOException x) {
        String m = String.valueOf(x.getMessage()).toLowerCase(Locale.ROOT);
        return m.contains("unsupported") || m.contains("multi input") || m.contains("multi output") || m.contains("coder");
    }

    /** Fora dos dados do jogo: executáveis e bibliotecas do Windows, que o celular não usa. */
    static boolean optional(String name) {
        String n = name.toLowerCase(Locale.ROOT);
        return !n.contains("nativepc_mt/") && (n.endsWith(".exe") || n.endsWith(".dll"));
    }

    private static void mkdirs(File d) throws IOException {
        if (!d.isDirectory() && !d.mkdirs() && !d.isDirectory()) throw new IOException("mkdir " + d);
    }
}
