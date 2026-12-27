package com.re5.recompiled;

import android.content.Context;
import android.content.SharedPreferences;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.provider.DocumentsContract;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;

/**
 * Saves numa pasta externa escolhida pelo jogador (fora da pasta do app, então não some ao apagar o jogo nem ao
 * desinstalar). O jogo grava no prefixo do Windows emulado, dentro da pasta do jogo:
 * <pre>
 *   Program Files (x86)/Steam/userdata/&lt;id&gt;/21690/...   (ISteamUser::GetUserDataFolder)
 *   Users/Player/SteamCloud/21690/...                    (ISteamRemoteStorage: a "nuvem")
 * </pre>
 * Sincronizar copia, em cada sentido, só o que é mais novo ou falta no outro lado (a data do arquivo é preservada):
 * o launcher traz da pasta antes de abrir o jogo e leva de volta quando o jogo fecha. Escolher a pasta e os botões
 * Exportar/Importar das configurações usam as mesmas funções. A pasta é um caminho de arquivo comum, então precisa
 * do acesso a todos os arquivos que o launcher já pede.
 */
public final class SaveSync {
    public static final String PREF_PATH = "save_ext_path";

    /** Pastas de saves dentro do prefixo e o nome que cada uma tem na pasta externa. */
    private static final String[][] ROOTS = {
            {"Program Files (x86)/Steam/userdata", "userdata"},
            {"Users/Player/SteamCloud", "SteamCloud"},
    };

    private SaveSync() {}

    private static File drive(Context c) {
        return new File(GameStorage.gameDir(c), "user/drive_c");
    }

    public static File[] roots(Context c) {
        File[] out = new File[ROOTS.length];
        for (int i = 0; i < ROOTS.length; i++) out[i] = new File(drive(c), ROOTS[i][0]);
        return out;
    }

    /** {arquivos, bytes} dos saves que o jogo tem agora. */
    public static long[] stats(Context c) {
        long[] st = new long[2];
        for (File r : roots(c)) count(r, st);
        return st;
    }

    private static void count(File f, long[] st) {
        if (f.isFile()) {
            st[0]++;
            st[1] += f.length();
        } else {
            File[] kids = f.listFiles();
            if (kids != null) for (File k : kids) count(k, st);
        }
    }

    public static File externalDir(Context c) {
        SharedPreferences p = c.getSharedPreferences(ControlsOptions.PREFS, Context.MODE_PRIVATE);
        String s = p.getString(PREF_PATH, "");
        return s.isEmpty() ? null : new File(s);
    }

    /** Etapa 3: há uma pasta de saves escolhida e o app consegue usá-la. */
    static boolean ready(Context c) {
        File d = externalDir(c);
        return d != null && hasAccess() && d.isDirectory() && d.canWrite();
    }

    public static void setExternalDir(Context c, File dir) {
        SharedPreferences.Editor e = c.getSharedPreferences(ControlsOptions.PREFS, Context.MODE_PRIVATE).edit();
        if (dir == null) e.remove(PREF_PATH); else e.putString(PREF_PATH, dir.getAbsolutePath());
        e.apply();
    }

    /** Caminho de arquivo da pasta escolhida no seletor (volume principal ou cartão). null = não deu para resolver. */
    public static File pathFromTree(Uri tree) {
        try {
            return pathFromId(DocumentsContract.getTreeDocumentId(tree));   // "primary:Documents/RE5"
        } catch (RuntimeException e) {
            return null;
        }
    }

    static File pathFromId(String id) {
        try {
            int i = id.indexOf(':');
            if (i < 0) return null;
            String vol = id.substring(0, i), rel = id.substring(i + 1);
            File base = "primary".equals(vol) ? Environment.getExternalStorageDirectory() : new File("/storage/" + vol);
            return rel.isEmpty() ? base : new File(base, rel);
        } catch (RuntimeException e) {
            return null;
        }
    }

    public static boolean hasAccess() {
        return Build.VERSION.SDK_INT < 30 || Environment.isExternalStorageManager();
    }

    /**
     * Passa a usar a pasta escolhida. Com um save diferente em cada lado, pergunta qual vale: a data não serve, porque um jogo
     * recém-aberto grava um save vazio e mais novo. O outro fica em save_backup/ na pasta do jogo. done roda na thread de UI.
     */
    static void choose(android.app.Activity a, File picked, Runnable done) {
        File dir = GameFolders.saveRoot(picked), game = GameStorage.gameDir(a);
        new Thread(() -> {
            try {
                GameFolders.adoptLoose(dir);
            } catch (IOException e) {
                a.runOnUiThread(() -> toast(a, L.t("Não consegui usar essa pasta.")));
                return;
            }
            if (!GameFolders.conflict(game, dir)) {
                finish(a, dir, done);
                return;
            }
            java.text.DateFormat f = java.text.DateFormat.getDateTimeInstance(java.text.DateFormat.SHORT, java.text.DateFormat.SHORT);
            String of = f.format(GameFolders.folderSave(dir).lastModified()), og = f.format(GameFolders.gameSave(game).lastModified());
            a.runOnUiThread(() -> {
                if (a.isFinishing() || a.isDestroyed()) return;
                new android.app.AlertDialog.Builder(a, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                        .setTitle(L.t("Qual save usar?"))
                        .setMessage(L.t("Há um save na pasta e outro no jogo, e eles são diferentes. O que você não escolher fica guardado em save_backup, na pasta do jogo.")
                                + "\n\n" + L.t("Save da pasta") + ": " + of + "\n" + L.t("Save do jogo") + ": " + og)
                        .setPositiveButton(L.t("Save da pasta"), (d, w) -> settle(a, game, dir, true, done))
                        .setNegativeButton(L.t("Save do jogo"), (d, w) -> settle(a, game, dir, false, done))
                        .setNeutralButton(L.t("Cancelar"), null).show();
            });
        }, "re5-save-choose").start();
    }

    private static void settle(android.app.Activity a, File game, File dir, boolean fromFolder, Runnable done) {
        new Thread(() -> {
            try {
                GameFolders.use(game, dir, fromFolder);
                finish(a, dir, done);
            } catch (IOException e) {
                a.runOnUiThread(() -> toast(a, L.t("Não consegui copiar os saves")));
            }
        }, "re5-save-settle").start();
    }

    private static void finish(android.app.Activity a, File dir, Runnable done) {
        setExternalDir(a, dir);
        boolean ok = pull(a) >= 0 && push(a) >= 0;
        a.runOnUiThread(() -> {
            toast(a, ok ? L.t("Pasta escolhida: ") + dir.getAbsolutePath() : L.t("Não consegui copiar os saves"));
            if (!a.isFinishing() && !a.isDestroyed()) done.run();
        });
    }

    private static void toast(Context c, String s) {
        android.widget.Toast.makeText(c, s, android.widget.Toast.LENGTH_LONG).show();
    }

    /** pasta -> jogo (o que é mais novo lá). Devolve quantos arquivos copiou, ou -1 se deu erro. */
    public static int pull(Context c) {
        File ext = externalDir(c);
        return ext == null ? 0 : sync(ext, c, true);
    }

    /** jogo -> pasta. */
    public static int push(Context c) {
        File ext = externalDir(c);
        return ext == null ? 0 : sync(ext, c, false);
    }

    private static synchronized int sync(File ext, Context c, boolean toGame) {
        if (!hasAccess()) return -1;
        int n = 0;
        try {
            if (!toGame && !ext.isDirectory() && !ext.mkdirs()) return -1;
            File[] game = roots(c);
            for (int i = 0; i < ROOTS.length; i++) {
                File outside = new File(ext, ROOTS[i][1]);
                n += toGame ? copyNewer(outside, game[i]) : copyNewer(game[i], outside);
            }
        } catch (IOException e) {
            return -1;
        }
        return n;
    }

    /** Copia de {@code from} para {@code to} o que falta ou é mais novo (com mais de 2 s de diferença). */
    private static int copyNewer(File from, File to) throws IOException {
        if (from.isDirectory()) {
            int n = 0;
            File[] kids = from.listFiles();
            if (kids != null) for (File k : kids) n += copyNewer(k, new File(to, k.getName()));
            return n;
        }
        if (!from.isFile()) return 0;
        if (to.isFile() && from.lastModified() - to.lastModified() <= 2000 && to.length() == from.length()) return 0;
        if (to.isFile() && to.lastModified() > from.lastModified() + 2000) return 0;   // o outro lado é mais novo
        File dir = to.getParentFile();
        if (dir != null && !dir.isDirectory() && !dir.mkdirs()) throw new IOException("mkdir " + dir);
        File tmp = new File(dir, to.getName() + ".re5tmp" + android.os.Process.myPid());
        try (InputStream in = new FileInputStream(from); OutputStream out = new FileOutputStream(tmp)) {
            byte[] buf = new byte[65536];
            int r;
            while ((r = in.read(buf)) > 0) out.write(buf, 0, r);
        }
        //noinspection ResultOfMethodCallIgnored
        tmp.setLastModified(from.lastModified());
        if (to.exists() && !to.delete()) throw new IOException("delete " + to);
        if (!tmp.renameTo(to)) throw new IOException("rename " + to);
        return 1;
    }
}
