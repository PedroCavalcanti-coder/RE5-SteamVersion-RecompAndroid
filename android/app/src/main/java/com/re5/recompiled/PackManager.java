package com.re5.recompiled;

import android.content.Context;

import org.json.JSONObject;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;

/**
 * Código do jogo gerado no PC: o zip pequeno que o RE5Builder devolve a partir do re5dx9.clean.exe do jogador.
 * Ao ser extraído na pasta do jogo (pelo card "Código do jogo" do launcher) ele deixa {@code re5pack/manifest.json},
 * {@code re5pack/libre5.so} (o jogo traduzido, ligado ao runtime) e o próprio re5dx9.clean.exe de que o código
 * veio. O jogo (nativePC_MT) e os mods entram pelos caminhos de sempre e não passam por aqui. O app não leva nada
 * do jogo: este arquivo é o que o jogador gerou da cópia dele.
 *
 * <p>O armazenamento externo não deixa carregar biblioteca nativa, então o {@code libre5.so} é copiado
 * para a área interna do app (somente leitura, exigência do Android 14 para código carregado).
 * Sem pacote, o app usa o {@code libre5.so} do próprio APK (builds de desenvolvimento).
 *
 * <p>{@link #ABI} é o contrato entre o libre5.so do pacote e este app (as funções nativas que o Java chama).
 * Tem que ser igual a PACK_ABI em scripts/pc_builder.py (tests/python/test_pc_builder.py confere). Suba os dois
 * juntos quando uma mudança aqui ou no runtime quebrar libre5.so já gerados: o jogador gera o zip de novo.
 */
public final class PackManager {
    public static final String DIR = "re5pack";
    public static final int FORMAT = 1;
    public static final int ABI = 2;
    /** Versão do port. O código compilado só vale na versão que o gerou: é nele que estão as correções. Igual ao versionName
     *  do build.gradle e a PACK_RELEASE de scripts/pc_builder.py (tests/python/test_versao.py confere). */
    public static final String RELEASE = "0.3";

    private PackManager() {}

    public static final class Pack {
        public int format;
        public int abi;
        public String release = "";
        public String target = "";
        public String exeName = GameStorage.CLEAN_EXE_NAME;
        public String exeSha256 = "";
        public boolean exeKnownBuild;
        public String libPath = "";
        public String libSha256 = "";
        public long libSize;
    }

    /** SHA-256 já calculados, por caminho+tamanho+data: hashear 16 MB (exe) ou 80 MB (.so) a cada olhada era o que travava a tela. */
    private static final java.util.Map<String, String> SHA_MEMO = new java.util.concurrent.ConcurrentHashMap<>();

    private static String shaOf(File f) {
        String key = f.getAbsolutePath() + "|" + f.length() + "|" + f.lastModified();
        String h = SHA_MEMO.get(key);
        if (h == null) {
            h = GameStorage.sha256(f);
            if (!"?".equals(h)) SHA_MEMO.put(key, h);
        }
        return h;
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
            p.abi = j.optInt("abi", 0);
            p.release = j.optString("release", "");
            p.target = j.optString("target", "");
            p.exeName = j.optString("exe", GameStorage.CLEAN_EXE_NAME);
            p.exeSha256 = j.optString("exe_sha256", "");
            p.exeKnownBuild = j.optBoolean("exe_known_build", false);
            p.libPath = j.optString("lib", DIR + "/libre5.so");
            p.libSha256 = j.optString("lib_sha256", "");
            p.libSize = j.optLong("lib_size", -1);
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
        if (stale(p)) return staleMessage(p);
        if (!"android-arm64".equals(p.target))
            return L.t("O pacote não é para Android ARM64: ") + p.target;
        File exe = new File(gameDir, p.exeName);
        if (!exe.isFile())
            return L.t("O pacote não trouxe o ") + p.exeName + L.t(". Gere o pacote de novo.");
        String h = shaOf(exe);
        if (!p.exeSha256.equalsIgnoreCase(h))
            return L.t("O executável da pasta do jogo não é o mesmo a partir do qual o pacote foi gerado.")
                    + "\n\nSHA-256: " + h + "\n" + L.t("do pacote: ") + p.exeSha256
                    + "\n\n" + L.t("O jogo decompilado só funciona com o executável de que foi decompilado. Decompile de novo.");
        File lib = new File(gameDir, p.libPath);
        if (!lib.isFile() || (p.libSize >= 0 && lib.length() != p.libSize))
            return L.t("O jogo decompilado (libre5.so) está faltando ou incompleto. Extraia o pacote de novo.");
        return null;
    }

    /** Código compilado por outra versão do port: o jogador tem de compilar de novo. */
    static boolean stale(Pack p) {
        return p.abi != ABI || !RELEASE.equals(p.release);
    }

    static String staleMessage(Pack p) {
        return L.t("Compile o jogo de novo") + ": " + L.t("o código compilado é da versão") + " "
                + (p.release.isEmpty() ? L.t("antiga") : p.release) + " " + L.t("e este app é a versão") + " " + RELEASE + ".\n\n"
                + L.t("As correções de erros ficam dentro do código compilado. Com o código antigo no app novo, os erros já corrigidos continuam acontecendo.")
                + "\n\n" + L.t("Seus saves e os arquivos do jogo continuam no lugar: só esta etapa precisa ser refeita.");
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
        if (!p.libSha256.equalsIgnoreCase(shaOf(src)))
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
            return L.t("Não foi possível copiar o jogo decompilado: ") + e.getMessage();
        }
        if (!tmp.renameTo(dst)) {
            tmp.delete();
            return L.t("Não foi possível gravar ") + dst;
        }
        dst.setReadOnly();
        return null;
    }

    /** O APK já traz o jogo compilado (versões de teste). */
    static boolean bundled(Context c) {
        return new File(c.getApplicationInfo().nativeLibraryDir, "libre5.so").isFile();
    }

    /** Etapa 2: jogo compilado do executável limpo e o executável certo na pasta. Confere SHA-256: fora da thread de UI. */
    static boolean codeReady(Context c, File gameDir) {
        Pack p = read(gameDir);
        if (p != null) return check(gameDir, p) == null;
        if (!bundled(c)) return false;
        File exe = new File(gameDir, GameStorage.CLEAN_EXE_NAME);
        return GameStorage.hasCleanAsset(c) || (exe.isFile() && GameStorage.CLEAN_EXE_SHA256.equalsIgnoreCase(shaOf(exe)));
    }

    /** Caminho absoluto do libre5.so do pacote, pronto para System.load; null se não há pacote. */
    public static String libPath(Context c) {
        // APK que traz o próprio libre5.so: vale o dele. Senão um pacote antigo na pasta do jogo escondia a versão nova.
        if (new File(c.getApplicationInfo().nativeLibraryDir, "libre5.so").isFile()) return null;
        File dir = GameStorage.gameDir(c);
        Pack p = read(dir);
        if (p == null) return null;
        File f = installedLib(c, p);
        return f.isFile() ? f.getAbsolutePath() : null;
    }

    public interface DescribeResult {
        /** Chamado da thread de trabalho. */
        void done(String text, boolean ok);
    }

    /** {@link #describe} numa thread própria: lê arquivos e confere SHA-256, o que nunca pode ficar na thread de UI. */
    public static void describeAsync(File gameDir, DescribeResult r) {
        new Thread(() -> {
            boolean[] ok = new boolean[1];
            String text = describe(gameDir, ok);
            r.done(text, ok[0]);
        }, "re5-code-state").start();
    }

    /** Linha de estado do card "Código do jogo"; {@code ok[0]} diz se está tudo pronto para jogar. */
    public static String describe(File gameDir, boolean[] ok) {
        Pack p = read(gameDir);
        if (p == null) {
            ok[0] = false;
            return L.t("Ainda não há jogo decompilado. Decompile aqui no celular ou no PC com o RE5Builder.");
        }
        String err = check(gameDir, p);
        ok[0] = err == null;
        if (err != null) return err;
        return L.t("Pronto") + (p.exeKnownBuild ? "" : " · " + L.t("executável diferente do de referência"));
    }
}
