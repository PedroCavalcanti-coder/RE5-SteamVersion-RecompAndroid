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
            boolean adopt = false;
            if (uuid == null || uuid.isEmpty()) {
                adopt = updatedInPlace(c);   // versão anterior ao marcador: o re5_lan.ini é deste aparelho mesmo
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
            if (adopt && ini.isFile()) {
                // Aquela versão jogava com o id do arquivo, e o jogo recusa o save de outro id.
                long id = ConfigOrigin.iniId(new String(java.nio.file.Files.readAllBytes(ini.toPath()), StandardCharsets.UTF_8));
                if (id > 0 && !prefs.contains(PREF_ID)) {
                    prefs.edit().putLong(PREF_ID, id).apply();
                    Log.i(TAG, "id de jogador da versão anterior mantido: #" + id);
                }
            } else if (ini.isFile() && !uuid.equals(mark) && !sameDevice(c, gameDir)) {   // reinstalado neste aparelho: é dele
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
        // O save manda: o jogo só o abre na conta que o gravou. Vindo de outra instalação, celular ou PC, usa o id dele.
        long inSave = GameFolders.saveAccount(GameFolders.gameSave(gameDir));
        if (inSave > 0) {
            long was = prefs.getLong(PREF_ID, 0);
            if (was != inSave) {
                Log.i(TAG, "id do save é #" + inSave + (was > 0 ? " e o do app era #" + was : "") + ": usando o do save");
                seedUserdata(gameDir, inSave);
                prefs.edit().putLong(PREF_ID, inSave).apply();
            }
            saveId(c, gameDir, inSave);
            return inSave;
        }
        long id = prefs.getLong(PREF_ID, 0);
        if (id >= 100000L && id <= 999999L) { saveId(c, gameDir, id); return id; }
        id = savedId(c, gameDir);   // reinstalado, ou dados do app apagados: o mesmo id, senão o jogo recusa o save
        if (id > 0) { prefs.edit().putLong(PREF_ID, id).apply(); return id; }
        id = 100000L + new java.security.SecureRandom().nextInt(900000);
        seedUserdata(gameDir, id);
        prefs.edit().putLong(PREF_ID, id).apply();
        saveId(c, gameDir, id);
        return id;
    }

    /** Copia para userdata/&lt;id&gt; a pasta de conta mais completa que houver, se a dele ainda não existir. */
    private static void seedUserdata(File gameDir, long id) {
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
    }

    /* re5_player.id, na pasta do jogo: "<id> <ANDROID_ID>". O ANDROID_ID é o mesmo depois de reinstalar o app neste
     * aparelho e outro em outro aparelho: a pasta copiada para um segundo celular não leva o id junto. */
    private static File idFile(File gameDir) { return new File(gameDir, "re5_player.id"); }

    @android.annotation.SuppressLint("HardwareIds")
    private static String device(Context c) {
        String s = android.provider.Settings.Secure.getString(c.getContentResolver(), android.provider.Settings.Secure.ANDROID_ID);
        return s == null ? "" : s;
    }

    /** O app foi atualizado por cima de uma versão que já estava neste aparelho (não é instalação nova). */
    private static boolean updatedInPlace(Context c) {
        try {
            android.content.pm.PackageInfo p = c.getPackageManager().getPackageInfo(c.getPackageName(), 0);
            return p.lastUpdateTime > p.firstInstallTime;
        } catch (android.content.pm.PackageManager.NameNotFoundException e) {
            return false;
        }
    }

    /** Uma cópia do save por versão do app, em save_backup/ na pasta do jogo, antes de a versão nova tocar nele. */
    private static void backupSave(Context c, File gameDir) {
        try {
            long v = c.getPackageManager().getPackageInfo(c.getPackageName(), 0).versionCode;
            File from = new File(gameDir, "user/drive_c/Users/Player/SteamCloud/21690"), to = new File(gameDir, "save_backup/antes_da_" + v);
            if (from.isDirectory() && !to.exists()) copyTree(from, to);
        } catch (Exception e) {
            Log.w(TAG, "cópia do save: " + e);
        }
    }

    /** Configurações vindas do PC (ou de outro celular) não valem aqui: ver {@link ConfigOrigin}. */
    static void ensureConfig(Context c, File gameDir) {
        SharedPreferences p = c.getSharedPreferences(ControlsOptions.PREFS, Context.MODE_PRIVATE);
        // Quem já abria o jogo neste aparelho (game_display_max, ou o id da 0.2.1) antes do marcador: as configurações são dele.
        boolean upgrade = !p.getBoolean("config_origin", false) && (p.contains("game_display_max") || p.contains(PREF_ID) || updatedInPlace(c));
        if (!gameDir.isDirectory()) return;
        backupSave(c, gameDir);
        if (ConfigOrigin.ensure(gameDir, device(c), upgrade)) Log.i(TAG, "configurações de outro aparelho guardadas; o jogo começa no padrão");
        p.edit().putBoolean("config_origin", true).apply();
    }

    private static void saveId(Context c, File gameDir, long id) {
        if (device(c).isEmpty() || !gameDir.isDirectory() || savedId(c, gameDir) == id) return;
        try (FileOutputStream out = new FileOutputStream(idFile(gameDir))) {
            out.write((id + " " + device(c)).getBytes(StandardCharsets.UTF_8));
        } catch (java.io.IOException e) {
            Log.w(TAG, "re5_player.id: " + e);
        }
    }

    /** O re5_player.id da pasta foi gravado por este aparelho (mesmo antes de uma reinstalação). */
    private static boolean sameDevice(Context c, File gameDir) {
        try (java.util.Scanner in = new java.util.Scanner(idFile(gameDir), "UTF-8")) {
            in.nextLong();
            return in.hasNext() && in.next().equals(device(c));
        } catch (Exception e) {
            return false;
        }
    }

    private static long savedId(Context c, File gameDir) {
        try (java.util.Scanner in = new java.util.Scanner(idFile(gameDir), "UTF-8")) {
            long id = in.nextLong();
            return id >= 100000L && id <= 999999L && in.hasNext() && in.next().equals(device(c)) ? id : 0;
        } catch (Exception e) {
            return 0;
        }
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
