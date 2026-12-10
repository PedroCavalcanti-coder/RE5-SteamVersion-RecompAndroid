package com.re5.recompiled;

import android.content.Context;
import android.content.pm.PackageInfo;
import android.system.Os;

import java.io.BufferedInputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * As ferramentas que geram o código do jogo no próprio celular (scripts/build_android_compiler.py).
 *
 * <p>O Android só executa programas que vieram no APK, na pasta de bibliotecas nativas, com nome
 * {@code lib*.so}: {@code libre5py.so} (Python 3.14), {@code libre5clang.so} e {@code libre5lld.so}
 * (clang/lld 18). O resto (biblioteca do Python, headers, sysroot, o runtime pré-compilado e os
 * scripts) vem em {@code assets/builder_tools.zip} e é extraído para a área interna na primeira vez
 * (e de novo quando o app é atualizado).
 *
 * <p>O lld escolhe o formato pelo nome com que é chamado ({@code ld.lld}); por isso a pasta
 * {@code bin/} tem atalhos com os nomes certos apontando para os executáveis do APK.
 */
public final class BuilderTools {
    static final String ASSET = "builder_tools.zip";
    static final String PY = "libre5py.so", CLANG = "libre5clang.so", LLD = "libre5lld.so";

    private BuilderTools() {}

    public static File root(Context c) {
        return new File(c.getFilesDir(), "builder-tools");
    }

    public static File bin(Context c) {
        return new File(c.getFilesDir(), "builder-bin");
    }

    public static File nativeDir(Context c) {
        return new File(c.getApplicationInfo().nativeLibraryDir);
    }

    /** O APK traz o gerador? (APK sem ele: só o zip do PC.) */
    public static boolean available(Context c) {
        if (!new File(nativeDir(c), PY).isFile() || !new File(nativeDir(c), CLANG).isFile()) return false;
        try (InputStream in = c.getAssets().open(ASSET)) {
            return true;
        } catch (IOException e) {
            return false;
        }
    }

    private static String stamp(Context c) {
        try {
            PackageInfo pi = c.getPackageManager().getPackageInfo(c.getPackageName(), 0);
            return pi.lastUpdateTime + "/" + pi.getLongVersionCode();
        } catch (Exception e) {
            return "?";
        }
    }

    public interface Progress {
        void onEntry(String name, long done);
    }

    /** Deixa as ferramentas prontas. Devolve null, ou a mensagem de erro. Roda fora da thread de UI. */
    public static String ensure(Context c, Progress progress) {
        File root = root(c);
        File ok = new File(root, ".extraido");
        String want = stamp(c);
        if (!(ok.isFile() && want.equals(readSmall(ok)))) {
            GameStorage.deleteTree(root);
            File part = new File(c.getFilesDir(), "builder-tools.part");
            GameStorage.deleteTree(part);
            if (!part.mkdirs()) return L.t("Não foi possível criar ") + part;
            long n = 0;
            try (ZipInputStream zin = new ZipInputStream(new BufferedInputStream(c.getAssets().open(ASSET), 1 << 16))) {
                ZipEntry e;
                byte[] buf = new byte[1 << 16];
                while ((e = zin.getNextEntry()) != null) {
                    File out = new File(part, e.getName());
                    if (!out.getCanonicalPath().startsWith(part.getCanonicalPath() + File.separator))
                        return L.t("Ferramentas do app inválidas: ") + e.getName();
                    if (e.isDirectory()) {
                        out.mkdirs();
                        continue;
                    }
                    File parent = out.getParentFile();
                    if (parent != null) parent.mkdirs();
                    try (OutputStream os = new FileOutputStream(out)) {
                        int r;
                        while ((r = zin.read(buf)) != -1) os.write(buf, 0, r);
                    }
                    if (progress != null) progress.onEntry(e.getName(), ++n);
                }
            } catch (IOException e) {
                GameStorage.deleteTree(part);
                return L.t("Não foi possível preparar as ferramentas do app: ") + e.getMessage();
            }
            if (!part.renameTo(root)) return L.t("Não foi possível gravar ") + root;
            writeSmall(ok, want);
        }
        return links(c);
    }

    /** bin/clang e bin/ld.lld apontando para os executáveis do APK (o caminho muda a cada atualização). */
    static String links(Context c) {
        File bin = bin(c);
        bin.mkdirs();
        String[][] l = {{"clang", CLANG}, {"ld.lld", LLD}};
        for (String[] p : l) {
            File link = new File(bin, p[0]);
            File target = new File(nativeDir(c), p[1]);
            if (!target.isFile()) return L.t("O app não trouxe ") + p[1];
            link.delete();
            try {
                Os.symlink(target.getAbsolutePath(), link.getAbsolutePath());
            } catch (Exception e) {
                return L.t("Não foi possível criar o atalho ") + link + ": " + e.getMessage();
            }
        }
        return null;
    }

    /** O comando e o ambiente para rodar o gerador. */
    static ProcessBuilder command(Context c, File exe, File game, File work, int jobs) {
        File root = root(c);
        File nat = nativeDir(c);
        ProcessBuilder pb = new ProcessBuilder(
                new File(nat, PY).getAbsolutePath(), "-u", "-X", "utf8",
                new File(root, "scripts/device_builder.py").getAbsolutePath(),
                "--tools", root.getAbsolutePath(), "--bin", bin(c).getAbsolutePath(),
                "--exe", exe.getAbsolutePath(), "--game", game.getAbsolutePath(),
                "--work", work.getAbsolutePath(), "--jobs", String.valueOf(jobs), "--resume");
        java.util.Map<String, String> env = pb.environment();
        env.put("PYTHONHOME", new File(root, "python").getAbsolutePath());
        env.put("PYTHONPATH", new File(root, "python/site-packages").getAbsolutePath());
        env.put("PYTHONDONTWRITEBYTECODE", "1");
        env.put("PYTHONIOENCODING", "utf-8");
        env.put("LD_LIBRARY_PATH", nat.getAbsolutePath());
        env.put("LIBCAPSTONE_PATH", nat.getAbsolutePath());
        env.put("TMPDIR", c.getCacheDir().getAbsolutePath());
        env.put("HOME", c.getFilesDir().getAbsolutePath());
        pb.redirectErrorStream(true);
        pb.directory(work);
        return pb;
    }

    private static String readSmall(File f) {
        try (InputStream in = new java.io.FileInputStream(f)) {
            byte[] b = new byte[256];
            int n = in.read(b);
            return n > 0 ? new String(b, 0, n, "UTF-8").trim() : "";
        } catch (IOException e) {
            return "";
        }
    }

    private static void writeSmall(File f, String s) {
        try (OutputStream o = new FileOutputStream(f)) {
            o.write(s.getBytes("UTF-8"));
        } catch (IOException ignored) {
        }
    }
}
