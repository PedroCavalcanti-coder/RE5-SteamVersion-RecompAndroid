package com.re5.recompiled;

import android.content.Context;
import android.database.Cursor;
import android.net.Uri;
import android.provider.OpenableColumns;

import org.json.JSONObject;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

/**
 * Mods que valem de verdade na pasta do jogo: ligar um mod COPIA os arquivos dele para dentro de nativePC_MT/ e
 * desligar devolve os originais. Antes de trocar qualquer arquivo, o original vai para um backup que fica guardado
 * para sempre (mods_backup/orig/, ao lado do jogo): só se apaga junto com o jogo. Se o arquivo original não existia
 * (o mod acrescenta um arquivo), o backup só anota isso e desligar apaga o arquivo.
 *
 * Quando dois mods trazem o mesmo arquivo, vale o mais alto na lista (a mesma prioridade do ModManager). O que
 * está aplicado fica em mods_backup/estado.json; {@link #plan} compara com os mods ligados e só mexe no que mudou,
 * então ligar um mod novo não recopia os outros. Cada arquivo é copiado para um temporário e renomeado, e o estado é
 * gravado antes de trocar o original, para uma queda no meio não perder o backup.
 *
 * O caminho do jogo é achado sem diferenciar maiúsculas: mods feitos no Windows trazem "NativePC_MT/Arc/..." e o jogo
 * extraído tem outra grafia; sem isso o mod criaria uma pasta paralela que o jogo não lê.
 */
public final class ModInstaller {

    public interface Callback {
        /** Chamado de uma thread de trabalho: {@code permille} de 0 a 1000 sobre o total de bytes. */
        void onProgress(String title, int permille, String file);
        /** {@code error} == null: terminou. */
        void onDone(String error);
    }

    private static final String DATA = GameStorage.DATA_DIR_NAME;   // nativePC_MT
    private static volatile boolean busy;

    private ModInstaller() {}

    public static boolean busy() {
        return busy;
    }

    public static File backupDir(Context c) {
        return new File(GameStorage.gameDir(c), "mods_backup");
    }

    // ------------------------------------------------------------------ estado

    /** backups: caminho -> o original existia (true) ou não (false). applied: caminho -> mod, tamanho e data. */
    private static final class State {
        final Map<String, Boolean> backups = new LinkedHashMap<>();
        final Map<String, String[]> applied = new LinkedHashMap<>();   // {mod, tamanho, data}
    }

    private static State readState(Context c) {
        State s = new State();
        File f = new File(backupDir(c), "estado.json");
        if (!f.isFile()) return s;
        try (InputStream in = new FileInputStream(f)) {
            JSONObject o = new JSONObject(new String(readAll(in), StandardCharsets.UTF_8));
            JSONObject b = o.optJSONObject("backups");
            if (b != null) for (java.util.Iterator<String> it = b.keys(); it.hasNext(); ) {
                String k = it.next();
                s.backups.put(k, b.optBoolean(k, true));
            }
            JSONObject a = o.optJSONObject("applied");
            if (a != null) for (java.util.Iterator<String> it = a.keys(); it.hasNext(); ) {
                String k = it.next();
                org.json.JSONArray v = a.optJSONArray(k);
                if (v != null && v.length() >= 3) s.applied.put(k, new String[]{v.optString(0), v.optString(1), v.optString(2)});
            }
        } catch (Exception ignored) {}
        return s;
    }

    private static void writeState(Context c, State s) throws IOException {
        File dir = backupDir(c);
        if (!dir.isDirectory() && !dir.mkdirs()) throw new IOException(L.t("Não consegui criar a pasta de backup: ") + dir);
        try {
            JSONObject o = new JSONObject();
            JSONObject b = new JSONObject();
            for (Map.Entry<String, Boolean> e : s.backups.entrySet()) b.put(e.getKey(), e.getValue());
            JSONObject a = new JSONObject();
            for (Map.Entry<String, String[]> e : s.applied.entrySet())
                a.put(e.getKey(), new org.json.JSONArray(java.util.Arrays.asList(e.getValue())));
            o.put("backups", b);
            o.put("applied", a);
            File tmp = new File(dir, "estado.json.tmp");
            try (OutputStream out = new FileOutputStream(tmp)) {
                out.write(o.toString().getBytes(StandardCharsets.UTF_8));
            }
            File dst = new File(dir, "estado.json");
            if (!tmp.renameTo(dst)) {
                //noinspection ResultOfMethodCallIgnored
                dst.delete();
                if (!tmp.renameTo(dst)) throw new IOException(L.t("Não consegui gravar o estado dos mods."));
            }
        } catch (org.json.JSONException e) {
            throw new IOException(e);
        }
    }

    // ------------------------------------------------------------------ plano

    private static final class Op {
        final boolean restore;
        final String rel;       // caminho dentro do jogo, com a grafia que o jogo já usa
        final File src;         // arquivo do mod (só quando aplica)
        final String mod;
        long bytes;
        Op(boolean restore, String rel, File src, String mod) {
            this.restore = restore;
            this.rel = rel;
            this.src = src;
            this.mod = mod;
        }
    }

    private static final class Plan {
        final List<Op> ops = new ArrayList<>();
        long bytes;
    }

    /** Há algo a copiar ou devolver para o jogo refletir os mods ligados? */
    public static boolean pending(Context c) {
        return !plan(c, readState(c)).ops.isEmpty();
    }

    public interface PendingResult {
        /** Chamado da thread de trabalho. */
        void done(boolean pending);
    }

    /**
     * Como {@link #pending}, numa thread própria: percorre os arquivos de todos os mods ligados, o que leva segundos
     * (dublagem: milhares de arquivos) e nunca pode rodar na thread de UI. Se a conferência falhar, diz que há trabalho
     * a fazer, e é o apply quem relata o erro.
     */
    public static void pendingAsync(Context c, PendingResult r) {
        final Context ctx = c.getApplicationContext();
        new Thread(() -> {
            boolean p;
            try {
                p = pending(ctx);
            } catch (Exception e) {
                p = true;
            }
            r.done(p);
        }, "re5-mods-plan").start();
    }

    private static Plan plan(Context c, State st) {
        File game = GameStorage.gameDir(c);
        // arquivo -> {mod, origem}; o primeiro mod ligado da lista vence
        Map<String, Object[]> want = new LinkedHashMap<>();
        CaseIndex ix = new CaseIndex();
        for (ModManager.Mod m : ModManager.list(c)) {
            if (!m.enabled || !m.valid) continue;
            File root = new File(m.dir, DATA);
            List<File> files = new ArrayList<>();
            walk(root, files);
            for (File f : files) {
                String rel = DATA + "/" + relative(root, f);
                String real = resolveCase(ix, game, rel);
                if (!want.containsKey(real)) want.put(real, new Object[]{m.folder, f});
            }
        }
        Plan p = new Plan();
        for (Map.Entry<String, String[]> e : st.applied.entrySet()) {
            if (want.containsKey(e.getKey())) continue;
            Op op = new Op(true, e.getKey(), null, e.getValue()[0]);
            File bk = new File(new File(backupDir(c), "orig"), e.getKey());
            op.bytes = bk.isFile() ? bk.length() : 0;
            p.ops.add(op);
        }
        for (Map.Entry<String, Object[]> e : want.entrySet()) {
            File src = (File) e.getValue()[1];
            String mod = (String) e.getValue()[0];
            String[] ap = st.applied.get(e.getKey());
            if (ap != null && ap[0].equals(mod) && ap[1].equals(String.valueOf(src.length()))
                    && ap[2].equals(String.valueOf(src.lastModified()))) continue;
            Op op = new Op(false, e.getKey(), src, mod);
            File cur = new File(game, e.getKey());
            op.bytes = src.length() + (!st.backups.containsKey(e.getKey()) && cur.isFile() ? cur.length() : 0);
            p.ops.add(op);
        }
        for (Op op : p.ops) p.bytes += Math.max(op.bytes, 1);
        return p;
    }

    private static void walk(File dir, List<File> out) {
        File[] kids = dir.listFiles();
        if (kids == null) return;
        for (File k : kids) {
            if (k.isDirectory()) walk(k, out);
            else if (k.isFile()) out.add(k);
        }
    }

    private static String relative(File root, File f) {
        return f.getAbsolutePath().substring(root.getAbsolutePath().length() + 1).replace(File.separatorChar, '/');
    }

    /**
     * Listagens de pasta do jogo, feitas uma vez cada: casar maiúsculas de milhares de arquivos de um mod listando a
     * pasta pai de cada um (como era) custava dezenas de segundos numa pasta lenta como a de Android/data.
     */
    private static final class CaseIndex {
        private final Map<String, Map<String, String>> byDir = new HashMap<>();   // pasta -> minúsculas -> nome real
        private final Map<String, java.util.Set<String>> exact = new HashMap<>();   // pasta -> nomes exatos

        /** Nome como a pasta {@code dir} o grafa; null se não existe. Exato primeiro, depois sem diferenciar maiúsculas. */
        String find(File dir, String part) {
            String key = dir.getPath();
            Map<String, String> lower = byDir.get(key);
            if (lower == null) {
                lower = new HashMap<>();
                java.util.Set<String> ex = new java.util.HashSet<>();
                File[] kids = dir.listFiles();
                if (kids != null) for (File k : kids) {
                    String n = k.getName();
                    ex.add(n);
                    lower.putIfAbsent(n.toLowerCase(Locale.ROOT), n);
                }
                byDir.put(key, lower);
                exact.put(key, ex);
            }
            if (exact.get(key).contains(part)) return part;
            return lower.get(part.toLowerCase(Locale.ROOT));
        }
    }

    /** Caminho como o jogo já grafa (sem diferenciar maiúsculas); o que não existe fica como o mod escreveu. */
    private static String resolveCase(CaseIndex ix, File root, String rel) {
        String[] parts = rel.split("/");
        StringBuilder out = new StringBuilder();
        File cur = root;
        boolean exists = true;
        for (String part : parts) {
            String name = part;
            if (exists) {
                String hit = ix.find(cur, part);
                if (hit != null) name = hit; else exists = false;
            }
            if (out.length() > 0) out.append('/');
            out.append(name);
            cur = new File(cur, name);
        }
        return out.toString();
    }

    // ------------------------------------------------------------------ aplicar

    /** Põe o jogo de acordo com os mods ligados. Roda numa thread; sem nada a fazer, termina na hora. */
    public static void apply(Context c, Callback cb) {
        final Context ctx = c.getApplicationContext();
        if (busy) {
            cb.onDone(L.t("Já há uma troca de arquivos em andamento."));
            return;
        }
        busy = true;
        new Thread(() -> {
            String err = null;
            try {
                err = run(ctx, cb);
            } catch (Exception e) {
                err = L.t("Erro ao passar os arquivos dos mods: ") + e;
            } finally {
                busy = false;
            }
            cb.onDone(err);
        }, "re5-mods").start();
    }

    private static String run(Context c, Callback cb) throws Exception {
        State st = readState(c);
        Plan plan = plan(c, st);
        if (plan.ops.isEmpty()) return null;
        File game = GameStorage.gameDir(c);
        File orig = new File(backupDir(c), "orig");
        // espaço: o que o backup e as cópias novas ocupam (margem de 64 MB)
        long need = 0;
        for (Op op : plan.ops) if (!op.restore) need += op.bytes;
        if (game.getUsableSpace() < need + (64L << 20))
            return L.t("Sem espaço para passar os arquivos: precisa de ") + GameStorage.formatSize(need) + L.t(" livres e há ")
                    + GameStorage.formatSize(game.getUsableSpace()) + ".";

        long[] done = {0};
        final long total = Math.max(plan.bytes, 1);
        long[] lastTick = {0};
        int n = 0;
        for (Op op : plan.ops) {
            n++;
            String title = op.restore ? L.t("Devolvendo os arquivos originais…") : L.t("Passando os arquivos do mod para o jogo…");
            String label = n + "/" + plan.ops.size() + " · " + op.rel;
            cb.onProgress(title, (int) (done[0] * 1000 / total), label);
            File gameFile = new File(game, op.rel);
            File bk = new File(orig, op.rel);
            if (op.restore) {
                Boolean existed = st.backups.get(op.rel);
                if (existed == null || existed) {
                    if (!bk.isFile()) return L.t("O backup do original não está mais aqui: ") + op.rel;
                    copyAtomic(bk, gameFile, done, total, lastTick, cb, title, label);
                } else if (gameFile.exists() && !gameFile.delete()) {
                    return L.t("Não consegui apagar: ") + op.rel;
                }
                st.applied.remove(op.rel);
            } else {
                if (!st.backups.containsKey(op.rel)) {   // primeira vez que um mod toca neste arquivo: guarda o original
                    if (gameFile.isFile()) {
                        copyAtomic(gameFile, bk, done, total, lastTick, cb, title, label);
                        st.backups.put(op.rel, true);
                    } else {
                        st.backups.put(op.rel, false);
                    }
                    writeState(c, st);   // o backup tem que constar antes de o original ser trocado
                }
                copyAtomic(op.src, gameFile, done, total, lastTick, cb, title, label);
                st.applied.put(op.rel, new String[]{op.mod, String.valueOf(op.src.length()), String.valueOf(op.src.lastModified())});
            }
            if (plan.ops.size() <= 500 || n % 25 == 0) writeState(c, st);
        }
        writeState(c, st);
        cb.onProgress(L.t("Pronto"), 1000, "");
        return null;
    }

    /** Copia para um temporário ao lado e renomeia: o destino nunca fica pela metade. */
    private static void copyAtomic(File from, File to, long[] done, long total, long[] lastTick, Callback cb,
                                   String title, String label) throws IOException {
        File dir = to.getParentFile();
        if (dir != null && !dir.isDirectory() && !dir.mkdirs()) throw new IOException(L.t("Não consegui criar a pasta: ") + dir);
        File tmp = new File(dir, to.getName() + ".re5tmp");
        try (InputStream in = new FileInputStream(from); OutputStream out = new FileOutputStream(tmp)) {
            byte[] buf = new byte[1 << 20];
            int r;
            while ((r = in.read(buf)) > 0) {
                out.write(buf, 0, r);
                done[0] += r;
                long now = System.nanoTime() / 1_000_000;
                if (now - lastTick[0] > 150) {
                    lastTick[0] = now;
                    cb.onProgress(title, (int) Math.min(1000, done[0] * 1000 / total), label);
                }
            }
        } catch (IOException e) {
            //noinspection ResultOfMethodCallIgnored
            tmp.delete();
            throw e;
        }
        if (to.exists() && !to.delete()) {
            //noinspection ResultOfMethodCallIgnored
            tmp.delete();
            throw new IOException(L.t("Não consegui substituir: ") + to);
        }
        if (!tmp.renameTo(to)) throw new IOException(L.t("Não consegui gravar: ") + to);
        //noinspection ResultOfMethodCallIgnored
        to.setLastModified(from.lastModified());
    }

    /** Tamanho do que está guardado em backup (para mostrar na tela). */
    public static long backupSize(Context c) {
        List<File> files = new ArrayList<>();
        walk(new File(backupDir(c), "orig"), files);
        long s = 0;
        for (File f : files) s += f.length();
        return s;
    }

    // ------------------------------------------------------------------ adicionar mod (zip ou rar)

    /**
     * Extrai o arquivo escolhido para uma pasta temporária, acha a pasta nativePC_MT (mesmo dentro de uma pasta a mais)
     * e cria mods/<nome> com ela. O mod nasce desligado. {@code onDone}: erro ou null.
     */
    public static void importArchive(Context c, Uri uri, Callback cb) {
        final Context ctx = c.getApplicationContext();
        String name = displayName(ctx, uri);
        String base = name.replaceAll("(?i)\\.(zip|rar)$", "").replaceAll("[\\\\/:*?\"<>|]", "_").trim();
        if (base.isEmpty()) base = "mod";
        final String modName = uniqueName(ModManager.modsDir(ctx), base);
        File tmp = new File(ModManager.modsDir(ctx), ".importando-" + System.currentTimeMillis());
        cb.onProgress(L.t("Extraindo o mod…"), 0, name);
        new ArchiveExtractor().extractArchive(ctx, uri, null, tmp, new ArchiveExtractor.Callback() {
            @Override public void onProgress(String currentFile, long processedCount, int permille) {
                cb.onProgress(L.t("Extraindo o mod…"), permille, currentFile);
            }

            @Override public void onSuccess(int totalFiles, long totalBytes) {
                try {
                    File root = findModRoot(tmp, 0);
                    if (root == null) {
                        GameStorage.deleteTree(tmp);
                        cb.onDone(L.t("Esse arquivo não parece um mod do RE5: não achei a pasta nativePC_MT dentro dele."));
                        return;
                    }
                    File dst = new File(ModManager.modsDir(ctx), modName);
                    if (!root.renameTo(dst)) {
                        GameStorage.deleteTree(tmp);
                        cb.onDone(L.t("Não consegui criar a pasta do mod."));
                        return;
                    }
                    if (!root.equals(tmp)) GameStorage.deleteTree(tmp);
                    cb.onDone(null);
                } catch (Exception e) {
                    GameStorage.deleteTree(tmp);
                    cb.onDone(L.t("Erro ao adicionar o mod: ") + e);
                }
            }

            @Override public void onError(String error) {
                GameStorage.deleteTree(tmp);
                cb.onDone(error);
            }
        });
    }

    /** Pasta que contém nativePC_MT: a própria, uma filha ou, no máximo, uma neta (arquivos com uma pasta a mais). */
    private static File findModRoot(File dir, int depth) {
        File[] kids = dir.listFiles();
        if (kids == null) return null;
        for (File k : kids) if (k.isDirectory() && k.getName().equalsIgnoreCase(DATA)) {
            if (!k.getName().equals(DATA)) {
                File fixed = new File(dir, DATA);
                if (!k.renameTo(fixed)) return null;
            }
            return dir;
        }
        if (depth >= 2) return null;
        for (File k : kids) if (k.isDirectory()) {
            File r = findModRoot(k, depth + 1);
            if (r != null) return r;
        }
        return null;
    }

    private static String uniqueName(File dir, String base) {
        String n = base;
        for (int i = 2; new File(dir, n).exists(); i++) n = base + "-" + i;
        return n;
    }

    private static String displayName(Context c, Uri uri) {
        try (Cursor q = c.getContentResolver().query(uri, new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (q != null && q.moveToFirst()) {
                String s = q.getString(0);
                if (s != null && !s.isEmpty()) return s;
            }
        } catch (Exception ignored) {}
        String last = uri.getLastPathSegment();
        return last != null ? last.substring(last.lastIndexOf('/') + 1) : "mod";
    }

    private static byte[] readAll(InputStream in) throws IOException {
        java.io.ByteArrayOutputStream out = new java.io.ByteArrayOutputStream();
        byte[] buf = new byte[8192];
        int n;
        while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
        return out.toByteArray();
    }

    /** Apaga a pasta de um mod (ele já foi desligado e devolvido antes). */
    public static void removeMod(Context c, String folder) {
        ModManager.setEnabled(c, folder, false);
        GameStorage.deleteTree(new File(ModManager.modsDir(c), folder));
    }

    @SuppressWarnings("unused")
    private static String lower(String s) {
        return s.toLowerCase(Locale.ROOT);
    }
}
