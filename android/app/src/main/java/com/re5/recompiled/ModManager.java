package com.re5.recompiled;

import android.content.Context;
import android.content.SharedPreferences;

import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Comparator;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;

/**
 * (Agora os mods ligados são COPIADOS para o jogo pelo ModInstaller, com backup dos originais; a camada RE5_MODS
 * do runtime não é mais usada pelo app.)
 * Mods de dados: cada pasta de <pasta do jogo>/mods/ é um mod, com o nome da pasta, imitando a pasta do jogo
 * (mods/<nome>/nativePC_MT/...). O launcher lista as pastas, cada uma com uma chave; as ligadas vão para o runtime
 * em RE5_MODS (ver runtime/src/core/vfs.c) e o arquivo do mod vence o do jogo, sem tocar no original. Quando duas
 * pastas têm o mesmo arquivo, vale a que vem antes na lista: o jogador sobe e desce os mods no card (a ordem fica
 * guardada); sem escolha dele, vale a ordem do pacote do PC e, depois, a alfabética. Um mod.json opcional dentro da
 * pasta ({"descricao": "...", "autores": "..."}) aparece no launcher.
 */
public final class ModManager {

    private static final String KEY = "mods_enabled";

    public static final class Mod {
        public String folder;
        public File dir;
        public boolean valid;        // tem nativePC_MT/
        public boolean enabled;
        public String description = "", authors = "";
    }

    private ModManager() {}

    public static File modsDir(Context c) {
        return new File(GameStorage.gameDir(c), "mods");
    }

    private static SharedPreferences prefs(Context c) {
        return c.getSharedPreferences(ControlsOptions.PREFS, Context.MODE_PRIVATE);
    }

    public static List<Mod> list(Context c) {
        List<Mod> out = new ArrayList<>();
        File[] dirs = modsDir(c).listFiles(f -> f.isDirectory() && !f.getName().startsWith("."));
        if (dirs == null) return out;
        Arrays.sort(dirs, Comparator.comparing(f -> f.getName().toLowerCase(Locale.ROOT)));
        dirs = byPriority(c, dirs);
        Set<String> on = prefs(c).getStringSet(KEY, new HashSet<>());
        for (File d : dirs) {
            Mod m = new Mod();
            m.folder = d.getName();
            m.dir = d;
            m.valid = new File(d, GameStorage.DATA_DIR_NAME).isDirectory();
            m.enabled = m.valid && on.contains(m.folder);
            readInfo(m);
            out.add(m);
        }
        return out;
    }

    // ---- prioridade: o PRIMEIRO da lista vence quando dois mods têm o mesmo arquivo (RE5_MODS, vfs.c)

    private static final String ORDER = "mods_order";

    /** A ordem que vale: a que o jogador escolheu; sem escolha, a do pacote do PC; o resto, alfabética no fim. */
    private static File[] byPriority(Context c, File[] alphabetical) {
        List<String> order = new ArrayList<>();
        String saved = prefs(c).getString(ORDER, "");
        if (!saved.isEmpty()) order.addAll(Arrays.asList(saved.split("\n")));
        else {
            PackManager.Pack p = PackManager.read(GameStorage.gameDir(c));
            if (p != null) order.addAll(p.mods);
        }
        List<File> out = new ArrayList<>();
        for (String name : order)
            for (File d : alphabetical)
                if (d.getName().equals(name) && !out.contains(d)) out.add(d);
        for (File d : alphabetical) if (!out.contains(d)) out.add(d);   // mods novos: menor prioridade
        return out.toArray(new File[0]);
    }

    /** Sobe ({@code delta} = -1) ou desce ({@code delta} = +1) um mod na lista de prioridade. */
    public static void move(Context c, String folder, int delta) {
        List<Mod> mods = list(c);
        int i = -1;
        for (int k = 0; k < mods.size(); k++) if (mods.get(k).folder.equals(folder)) i = k;
        int j = i + delta;
        if (i < 0 || j < 0 || j >= mods.size()) return;
        List<String> names = new ArrayList<>();
        for (Mod m : mods) names.add(m.folder);
        names.add(j, names.remove(i));
        prefs(c).edit().putString(ORDER, android.text.TextUtils.join("\n", names)).apply();
    }

    public static void setEnabled(Context c, String folder, boolean enabled) {
        Set<String> on = new HashSet<>(prefs(c).getStringSet(KEY, new HashSet<>()));
        if (enabled) on.add(folder); else on.remove(folder);
        prefs(c).edit().putStringSet(KEY, on).apply();
    }

    /** Valor de RE5_MODS: pastas ligadas e válidas, separadas por ';' ("" = jogo original). */
    public static String overlay(Context c) {
        StringBuilder sb = new StringBuilder();
        for (Mod m : list(c)) {
            if (!m.enabled) continue;
            if (sb.length() > 0) sb.append(';');
            sb.append(m.dir.getAbsolutePath());
        }
        return sb.toString();
    }

    private static void readInfo(Mod m) {
        File f = new File(m.dir, "mod.json");
        if (!f.isFile() || f.length() > 64 * 1024) return;
        try (InputStream in = new FileInputStream(f)) {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buf = new byte[4096];
            int n;
            while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
            JSONObject o = new JSONObject(new String(out.toByteArray(), StandardCharsets.UTF_8));
            m.description = o.optString("descricao", "");
            m.authors = o.optString("autores", "");
        } catch (Exception ignored) {}
    }
}
