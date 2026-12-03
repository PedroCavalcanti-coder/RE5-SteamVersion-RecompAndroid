package com.re5.recompiled;

import android.content.Context;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/**
 * Pacote do PC: o zip que o builder do PC devolve (jogo + mods + código traduzido já compilado).
 * Ao extrair para a pasta do jogo ele deixa {@code re5pack/manifest.json} e {@code re5pack/libre5.so}
 * (o jogo traduzido do exe do próprio jogador, ligado ao runtime). O app não leva nada do jogo:
 * este arquivo é o que o jogador gerou da cópia dele.
 *
 * <p>O armazenamento externo não deixa carregar biblioteca nativa, então o {@code libre5.so} é copiado
 * para a área interna do app (somente leitura, exigência do Android 14 para código carregado).
 * Sem pacote, o app usa o {@code libre5.so} do próprio APK (builds de desenvolvimento).
 */
public final class PackManager {
    public static final String DIR = "re5pack";
    public static final int FORMAT = 1;

    private PackManager() {}

    public static final class Pack {
        public int format;
        public String target = "";
        public String exeName = GameStorage.CLEAN_EXE_NAME;
        public String exeSha256 = "";
        public boolean exeKnownBuild;
        public String libPath = "";
        public String libSha256 = "";
        public long libSize;
        public final List<String> mods = new ArrayList<>();
    }

    public static File manifestFile(File gameDir) {
        return new File(new File(gameDir, DIR), "manifest.json");
    }

    /** O manifesto do pacote extraído em {@code gameDir}; null se não há pacote ou ele é ilegível. */
    public static Pack read(File gameDir) {
        File f = manifestFile(gameDir);
        if (!f.isFile()) return null;
        try (InputStream in = new FileInputStream(f)) {
            java.io.ByteArrayOutputStream bo = new java.io.ByteArrayOutputStream();
            byte[] buf = new byte[8192];
            int r;
            while ((r = in.read(buf)) != -1) bo.write(buf, 0, r);
            JSONObject j = new JSONObject(bo.toString("UTF-8"));
            Pack p = new Pack();
            p.format = j.optInt("format", 0);
            p.target = j.optString("target", "");
            p.exeName = j.optString("exe", GameStorage.CLEAN_EXE_NAME);
            p.exeSha256 = j.optString("exe_sha256", "");
            p.exeKnownBuild = j.optBoolean("exe_known_build", false);
            p.libPath = j.optString("lib", DIR + "/libre5.so");
            p.libSha256 = j.optString("lib_sha256", "");
            p.libSize = j.optLong("lib_size", -1);
            JSONArray m = j.optJSONArray("mods");
            if (m != null) for (int i = 0; i < m.length(); i++) p.mods.add(m.getString(i));
            return p;
        } catch (Exception e) {
            return null;
        }
    }

    /** null se o pacote está inteiro e casa com o exe da pasta; senão a mensagem para o jogador. */
    public static String check(File gameDir, Pack p) {
        if (p.format != FORMAT)
            return L.t("O pacote foi feito por uma versão do launcher de PC que este app não entende (formato ")
                    + p.format + L.t("). Gere o pacote de novo com a versão atual.");
        if (!"android-arm64".equals(p.target))
            return L.t("O pacote não é para Android ARM64: ") + p.target;
        File exe = new File(gameDir, p.exeName);
        if (!exe.isFile())
            return L.t("O pacote não trouxe o ") + p.exeName + L.t(". Gere o pacote de novo.");
        String h = GameStorage.sha256(exe);
        if (!p.exeSha256.equalsIgnoreCase(h))
            return L.t("O executável da pasta do jogo não é o mesmo a partir do qual o pacote foi gerado.")
                    + "\n\nSHA-256: " + h + "\n" + L.t("do pacote: ") + p.exeSha256
                    + "\n\n" + L.t("O código do jogo só funciona com o executável de que foi traduzido. Gere o pacote de novo.");
        File lib = new File(gameDir, p.libPath);
        if (!lib.isFile() || (p.libSize >= 0 && lib.length() != p.libSize))
            return L.t("O código traduzido do jogo (libre5.so) está faltando ou incompleto. Extraia o pacote de novo.");
        return null;
    }

    private static File nativeDir(Context c) {
        return new File(c.getFilesDir(), "native");
    }

    private static File installedLib(Context c, Pack p) {
        String tag = p.libSha256.length() >= 16 ? p.libSha256.substring(0, 16) : "x";
        return new File(nativeDir(c), "libre5-" + tag + ".so");
    }

    /**
     * Deixa o libre5.so do pacote pronto para carregar. Sem pacote não faz nada (null).
     * Devolve a mensagem de erro, ou null se está pronto. Roda fora da thread de UI.
     */
    public static String prepare(Context c, File gameDir) {
        Pack p = read(gameDir);
        if (p == null) return null;
        String err = check(gameDir, p);
        if (err != null) return err;
        File dst = installedLib(c, p);
        if (dst.isFile() && dst.length() == p.libSize) return null;          // já copiado
        File src = new File(gameDir, p.libPath);
        if (!p.libSha256.equalsIgnoreCase(GameStorage.sha256(src)))
            return L.t("O libre5.so do pacote está corrompido (SHA-256 não confere). Extraia o pacote de novo.");
        File[] old = nativeDir(c).listFiles();
        if (old != null) for (File o : old) o.delete();                       // versões antigas
        nativeDir(c).mkdirs();
        File tmp = new File(dst.getPath() + ".part");
        try (InputStream in = new FileInputStream(src); OutputStream out = new FileOutputStream(tmp)) {
            byte[] buf = new byte[1 << 20];
            int r;
            while ((r = in.read(buf)) != -1) out.write(buf, 0, r);
        } catch (IOException e) {
            tmp.delete();
            return L.t("Não foi possível copiar o código do jogo: ") + e.getMessage();
        }
        if (!tmp.renameTo(dst)) {
            tmp.delete();
            return L.t("Não foi possível gravar ") + dst;
        }
        dst.setReadOnly();
        return null;
    }

    /** Caminho absoluto do libre5.so do pacote, pronto para System.load; null se não há pacote. */
    public static String libPath(Context c) {
        File dir = GameStorage.gameDir(c);
        Pack p = read(dir);
        if (p == null) return null;
        File f = installedLib(c, p);
        return f.isFile() ? f.getAbsolutePath() : null;
    }

    public static String summary(Pack p) {
        return String.format(Locale.getDefault(), L.t("Pacote do PC: %d mod(s)%s"), p.mods.size(),
                p.exeKnownBuild ? "" : L.t(" · executável diferente do de referência"));
    }
}
