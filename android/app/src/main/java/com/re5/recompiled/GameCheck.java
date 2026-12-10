package com.re5.recompiled;

import java.io.File;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/**
 * Confere a pasta do jogo depois de extrair o .zip/.rar e diz exatamente o que falta.
 *
 * <p>O executável não entra aqui: o código do jogo vem do card "Código do jogo" (clean ou pacote),
 * e é conferido ao jogar. Aqui só os dados ({@code nativePC_MT}), comparados com a instalação da
 * Steam de referência (1152 .arc em Image/Archive). Nomes sem diferença de maiúsculas, como a VFS
 * do runtime.
 *
 * <p>Também arruma os jeitos comuns de compactar o jogo: tudo dentro de uma pasta a mais
 * ("Resident Evil 5/nativePC_MT/..."), ou só o conteúdo de nativePC_MT sem a pasta.
 * Sem dependência do Android: testado na JVM (GameCheckTest).
 */
public final class GameCheck {
    public static final String DATA = "nativePC_MT";
    /** Image/Archive da instalação de referência tem 1152 .arc; abaixo disto falta parte do jogo. */
    static final int MIN_ARCS = 1100;
    /** Pastas de nativePC_MT sem as quais o jogo não abre (estão todas na instalação da Steam). */
    static final String[] REQUIRED_DIRS = {"Image/Archive", "sound", "system", "etc", "effect", "pawn", "stage", "id"};
    static final String[] REQUIRED_FILES = {"system/shader.arc"};
    /** Pastas de nativePC_MT que identificam o conteúdo dela quando ela veio sem a pasta. */
    static final String[] MARKERS = {"Image", "sound", "system", "effect", "pawn", "stage"};
    private static final int SEARCH_DEPTH = 3;

    private GameCheck() {}

    public static final class Result {
        public final List<String> missing = new ArrayList<>();
        public int arcs = -1;
        public boolean hasData;
        public boolean ok() { return hasData && missing.isEmpty(); }
    }

    /** Filho de {@code dir} com esse nome, sem diferença de maiúsculas; null se não há. */
    static File child(File dir, String name) {
        File exact = new File(dir, name);
        if (exact.exists()) return exact;
        String[] names = dir.list();
        if (names != null) for (String n : names) if (n.equalsIgnoreCase(name)) return new File(dir, n);
        return null;
    }

    /** Caminho relativo com '/', sem diferença de maiúsculas em cada trecho. */
    static File path(File dir, String rel) {
        File cur = dir;
        for (String part : rel.split("/")) {
            if (cur == null) return null;
            cur = child(cur, part);
        }
        return cur;
    }

    public static Result check(File gameDir) {
        Result r = new Result();
        File data = child(gameDir, DATA);
        r.hasData = data != null && data.isDirectory();
        if (!r.hasData) return r;
        for (String d : REQUIRED_DIRS) {
            File f = path(data, d);
            if (f == null || !f.isDirectory()) r.missing.add(DATA + "/" + d + "/");
        }
        for (String fn : REQUIRED_FILES) {
            File f = path(data, fn);
            if (f == null || !f.isFile() || f.length() == 0) r.missing.add(DATA + "/" + fn);
        }
        File arc = path(data, "Image/Archive");
        if (arc != null && arc.isDirectory()) {
            String[] l = arc.list((d, n) -> n.toLowerCase(Locale.ROOT).endsWith(".arc"));
            r.arcs = l == null ? 0 : l.length;
        }
        return r;
    }

    /** Problemas do resultado, para o jogador; null se está tudo lá. */
    public static String message(Result r, File gameDir) {
        if (!r.hasData)
            return L.t("O arquivo não tem a pasta nativePC_MT (os dados do jogo). Compacte a pasta do jogo da Steam inteira, com a nativePC_MT dentro.")
                    + "\n\n" + L.t("Conteúdo da pasta do jogo: ") + listing(gameDir);
        StringBuilder sb = new StringBuilder();
        if (!r.missing.isEmpty()) {
            sb.append(L.t("Faltam partes dos dados do jogo:"));
            for (String m : r.missing) sb.append("\n• ").append(m);
        }
        if (r.arcs >= 0 && r.arcs < MIN_ARCS) {
            if (sb.length() > 0) sb.append("\n\n");
            sb.append(L.t("A pasta nativePC_MT/Image/Archive tem ")).append(r.arcs)
                    .append(L.t(" arquivos .arc; a instalação completa da Steam tem 1152. O arquivo compactado provavelmente está incompleto (download cortado ou parte não copiada)."));
            return sb.toString();
        }
        if (sb.length() == 0) return null;
        sb.append("\n\n").append(L.t("Compacte a pasta do jogo da Steam inteira e extraia de novo: o que já foi extraído é aproveitado."));
        return sb.toString();
    }

    public static String messageOrNull(File gameDir) {
        Result r = check(gameDir);
        if (r.ok() && (r.arcs < 0 || r.arcs >= MIN_ARCS)) return null;
        return message(r, gameDir);
    }

    private static String listing(File dir) {
        String[] l = dir.list();
        if (l == null || l.length == 0) return L.t("(vazia)");
        java.util.Arrays.sort(l, String.CASE_INSENSITIVE_ORDER);
        StringBuilder sb = new StringBuilder();
        int n = 0;
        for (String s : l) {
            if (n++ == 12) {
                sb.append(", …");
                break;
            }
            if (sb.length() > 0) sb.append(", ");
            sb.append(new File(dir, s).isDirectory() ? s + "/" : s);
        }
        return sb.toString();
    }

    // ------------------------------------------------------------------ arrumar o que veio

    /**
     * Deixa nativePC_MT direto na pasta do jogo. Devolve o que fez (para o log), ou null.
     * Só mexe quando a pasta do jogo ainda não tem nativePC_MT.
     */
    public static String normalize(File gameDir) {
        if (child(gameDir, DATA) != null) return null;
        File parent = findDataParent(gameDir, SEARCH_DEPTH, false);
        if (parent != null) {
            File[] kids = parent.listFiles();
            if (kids != null) for (File k : kids) mergeInto(k, new File(gameDir, k.getName()));
            // apaga as pastas que sobraram vazias entre gameDir e parent
            for (File f = parent; f != null && !f.equals(gameDir); f = f.getParentFile()) {
                String[] left = f.list();
                if (left == null || left.length == 0) f.delete();
                else break;
            }
            return "subiu " + parent.getName() + "/";
        }
        // só o conteúdo de nativePC_MT, sem a pasta
        int marks = 0;
        for (String m : MARKERS) if (child(gameDir, m) != null) marks++;
        if (marks >= 3) {
            File data = new File(gameDir, DATA);
            data.mkdirs();
            File[] kids = gameDir.listFiles();
            if (kids != null) for (File k : kids) {
                if (k.equals(data) || !k.isDirectory() || !isDataChild(k.getName())) continue;
                mergeInto(k, new File(data, k.getName()));
            }
            return "criou " + DATA + "/";
        }
        return null;
    }

    /** Pastas que só existem dentro de nativePC_MT. */
    static boolean isDataChild(String name) {
        for (String s : new String[]{"Image", "sound", "system", "etc", "effect", "pawn", "stage", "id", "movie", "dlc"})
            if (s.equalsIgnoreCase(name)) return true;
        return false;
    }

    /** A pasta (abaixo de dir, até depth níveis) que contém nativePC_MT. */
    static File findDataParent(File dir, int depth, boolean skipSelf) {
        File d = skipSelf ? null : child(dir, DATA);
        if (d != null && d.isDirectory()) return dir;
        if (depth == 0) return null;
        File[] kids = dir.listFiles(File::isDirectory);
        if (kids == null) return null;
        for (File k : kids) {
            if (k.getName().equalsIgnoreCase(DATA) || k.getName().equals("re5pack")) continue;
            File f = findDataParent(k, depth - 1, false);
            if (f != null) return f;
        }
        return null;
    }

    /** Move src para dest juntando pastas (renameTo falha se dest já existe). */
    static void mergeInto(File src, File dest) {
        if (src.isDirectory()) {
            if (!dest.exists() && src.renameTo(dest)) return;
            dest.mkdirs();
            File[] kids = src.listFiles();
            if (kids != null) for (File k : kids) mergeInto(k, new File(dest, k.getName()));
            src.delete();
        } else {
            if (dest.exists()) dest.delete();
            src.renameTo(dest);
        }
    }
}
