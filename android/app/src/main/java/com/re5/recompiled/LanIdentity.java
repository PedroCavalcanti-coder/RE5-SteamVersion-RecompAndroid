package com.re5.recompiled;

import android.content.Context;
import android.content.SharedPreferences;
import android.util.Log;

import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.util.UUID;

/**
 * Identidade LAN (re5_lan.ini) própria de cada instalação.
 *
 * O jogo guarda o ID de jogador no re5_lan.ini, dentro da pasta do jogo. Copiada a pasta (ou o mesmo zip extraído
 * em dois celulares), os aparelhos ficam com o MESMO ID e cada um descarta o anúncio do outro achando que é o seu:
 * "Busca de salas concluída: 0 sala(s)". O runtime tenta detectar a cópia por uma chave feita do hostname, que no
 * Android é igual em todos os aparelhos. Aqui cada instalação tem um UUID (nas preferências, fora da pasta do jogo) e
 * um marcador re5_lan.owner ao lado do arquivo; se o marcador não for o desta instalação, o re5_lan.ini veio de outro
 * lugar e é apagado: o runtime cria um ID novo (aleatório) na abertura. O nome e o país do jogador voltam ao padrão.
 */
final class LanIdentity {
    private static final String TAG = "RE5LanIdentity";
    private static final String PREF_UUID = "install_uuid";

    private LanIdentity() {}

    static void ensureOwned(Context c, File gameDir) {
        try {
            SharedPreferences prefs = c.getSharedPreferences(ControlsOptions.PREFS, Context.MODE_PRIVATE);
            String uuid = prefs.getString(PREF_UUID, "");
            if (uuid == null || uuid.isEmpty()) {
                uuid = UUID.randomUUID().toString();
                prefs.edit().putString(PREF_UUID, uuid).apply();
            }
            File ini = new File(gameDir, "user/drive_c/Users/Player/re5_lan.ini");
            File owner = new File(ini.getParentFile(), "re5_lan.owner");
            String mark = "";
            if (owner.isFile()) {
                byte[] b = new byte[(int) Math.min(owner.length(), 256)];
                try (java.io.FileInputStream in = new java.io.FileInputStream(owner)) {
                    int n = in.read(b);
                    mark = new String(b, 0, Math.max(n, 0), StandardCharsets.UTF_8).trim();
                }
            }
            if (ini.isFile() && !uuid.equals(mark)) {
                Log.w(TAG, "re5_lan.ini de outra instalação (" + (mark.isEmpty() ? "sem marcador" : "marcador diferente")
                        + "): apagado; o jogo cria uma identidade LAN nova");
                //noinspection ResultOfMethodCallIgnored
                ini.delete();
            }
            if (!uuid.equals(mark)) {
                //noinspection ResultOfMethodCallIgnored
                ini.getParentFile().mkdirs();
                try (FileOutputStream out = new FileOutputStream(owner)) {
                    out.write(uuid.getBytes(StandardCharsets.UTF_8));
                }
            }
        } catch (Exception e) {
            Log.w(TAG, "identidade LAN: " + e);
        }
    }

    private static final String PREF_ID = "lan_player_id";

    /**
     * ID de jogador LAN (RE5_STEAM_ID) desta instalação: sorteado UMA vez e guardado. Tem que ser fixo porque o save do
     * jogo fica em Steam/userdata/&lt;ID&gt;/21690: um ID novo a cada abertura criaria um save novo a cada vez. Ao criar o
     * ID, copia para a pasta dele o save mais completo que já existir (o ID anterior, o mesmo nos dois aparelhos), para
     * não perder progresso; a pasta antiga fica onde está.
     */
    static long stableId(Context c, File gameDir) {
        SharedPreferences prefs = c.getSharedPreferences(ControlsOptions.PREFS, Context.MODE_PRIVATE);
        long id = prefs.getLong(PREF_ID, 0);
        if (id >= 100000L && id <= 999999L) return id;
        id = 100000L + new java.security.SecureRandom().nextInt(900000);
        try {
            File userdata = new File(gameDir, "user/drive_c/Program Files (x86)/Steam/userdata");
            File target = new File(userdata, String.valueOf(id));
            File best = null;
            long bestBytes = 0;
            File[] dirs = userdata.listFiles(File::isDirectory);
            if (dirs != null) for (File d : dirs) {
                if (!d.getName().matches("\\d+")) continue;
                long b = GameStorage.sizeOf(d);
                if (b > bestBytes || (b == bestBytes && best != null && d.lastModified() > best.lastModified())) {
                    best = d;
                    bestBytes = b;
                }
            }
            if (best != null && bestBytes > 0 && !target.exists()) {
                copyTree(best, target);
                Log.i(TAG, "save de #" + best.getName() + " copiado para o ID novo #" + id + " (" + bestBytes + " bytes)");
            }
        } catch (Exception e) {
            Log.w(TAG, "migração do save: " + e);
        }
        prefs.edit().putLong(PREF_ID, id).apply();
        return id;
    }

    private static void copyTree(File from, File to) throws java.io.IOException {
        if (from.isDirectory()) {
            if (!to.isDirectory() && !to.mkdirs()) throw new java.io.IOException("mkdir " + to);
            File[] kids = from.listFiles();
            if (kids != null) for (File k : kids) copyTree(k, new File(to, k.getName()));
            return;
        }
        try (java.io.InputStream in = new java.io.FileInputStream(from); FileOutputStream out = new FileOutputStream(to)) {
            byte[] buf = new byte[1 << 16];
            int r;
            while ((r = in.read(buf)) > 0) out.write(buf, 0, r);
        }
        //noinspection ResultOfMethodCallIgnored
        to.setLastModified(from.lastModified());
    }
}
