package com.re5.recompiled;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.net.Uri;
import android.os.Build;
import android.os.IBinder;
import android.os.PowerManager;
import android.os.SystemClock;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.io.PrintWriter;
import java.nio.charset.StandardCharsets;

/**
 * Gera o código do jogo no próprio celular: o mesmo trabalho do RE5Builder do PC (catálogo, tradução
 * x86 para C, compilação e ligação), com o Python e o compilador que vêm no APK (BuilderTools).
 *
 * <p>Leva tempo (horas num celular médio), então roda num serviço em primeiro plano, com a CPU
 * acordada e progresso na notificação. Se o sistema matar o processo, a próxima rodada retoma do
 * que já ficou pronto (device_builder.py --resume). No fim, a pasta do jogo tem
 * {@code re5pack/manifest.json} e {@code re5pack/libre5.so}, como depois do zip do PC, e o
 * PackManager faz o resto.
 */
public class BuildService extends Service {
    private static final String CHANNEL = "re5_build";
    private static final int NOTIF_ID = 7;
    private static final String EXTRA_URI = "uri";

    public static final class State {
        public volatile boolean running, finished, reported, cancel;
        public volatile String title = "", detail = "", error;
        public volatile int permille, step;
        public volatile long startedAt;
    }

    public static final State state = new State();

    private PowerManager.WakeLock wake;
    private volatile Process proc;
    private long lastNotify;

    public static boolean start(Context ctx, Uri exe) {
        if (state.running || ExtractService.state.running) return false;
        state.running = true;
        state.finished = false;
        state.reported = false;
        state.cancel = false;
        state.error = null;
        state.title = L.t("Preparando…");
        state.detail = "";
        state.permille = 0;
        state.step = 0;
        state.startedAt = SystemClock.elapsedRealtime();
        Intent i = new Intent(ctx, BuildService.class);
        if (exe != null) i.putExtra(EXTRA_URI, exe.toString());
        try {
            ctx.startForegroundService(i);
        } catch (RuntimeException e) {
            state.running = false;
            state.error = e.getMessage();
            return false;
        }
        return true;
    }

    public static void cancel() {
        state.cancel = true;
    }

    /** Pasta de trabalho (uns 4 GB durante a geração; apagada no fim). Fica fora da pasta do jogo. */
    public static File workDir(Context c) {
        File base = c.getExternalFilesDir(null);
        if (base == null) base = c.getFilesDir();
        return new File(base, "builder-work");
    }

    /** Ficou uma geração pela metade (o sistema matou o app no meio)? */
    public static boolean hasPartial(Context c) {
        File[] l = workDir(c).listFiles((d, n) -> n.startsWith("re5-builder-"));
        return l != null && l.length > 0;
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        NotificationManager nm = getSystemService(NotificationManager.class);
        if (nm != null && nm.getNotificationChannel(CHANNEL) == null)
            nm.createNotificationChannel(new NotificationChannel(CHANNEL, L.t("Decompilação do jogo"),
                    NotificationManager.IMPORTANCE_LOW));
        Notification n = notification();
        if (Build.VERSION.SDK_INT >= 29) startForeground(NOTIF_ID, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_DATA_SYNC);
        else startForeground(NOTIF_ID, n);
        if (intent == null) {
            finish(null);
            return START_NOT_STICKY;
        }
        PowerManager pm = getSystemService(PowerManager.class);
        if (pm != null) {
            wake = pm.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "re5:build");
            wake.acquire(8 * 60 * 60 * 1000L);
        }
        String u = intent.getStringExtra(EXTRA_URI);
        Uri uri = u != null ? Uri.parse(u) : null;
        new Thread(() -> finish(run(uri, nm)), "re5-build").start();
        return START_NOT_STICKY;
    }

    /** O trabalho todo. Devolve null se deu certo, ou a mensagem de erro. */
    private String run(Uri uri, NotificationManager nm) {
        File game = GameStorage.gameDir(this);
        File work = workDir(this);
        work.mkdirs();
        File input = new File(work, GameStorage.CLEAN_EXE_NAME);
        if (uri != null) {
            state.title = L.t("Copiando o executável…");
            String err = copy(uri, input);
            if (err != null) return err;
        } else if (!input.isFile()) {
            File inGame = new File(game, GameStorage.CLEAN_EXE_NAME);
            if (!inGame.isFile()) return L.t("Escolha o re5dx9.clean.exe para decompilar o jogo.");
            input = inGame;
        }
        state.title = L.t("Preparando as ferramentas (só na primeira vez)…");
        String err = BuilderTools.ensure(this, (name, done) -> {
            state.detail = done + " " + L.t("arquivos");
            notifyThrottled(nm);
        });
        if (err != null) return err;
        if (state.cancel) return L.t("Cancelado.");

        int cores = Runtime.getRuntime().availableProcessors();
        int jobs = Math.max(1, Math.min(4, cores / 2));    // o script ainda limita pela RAM livre
        ProcessBuilder pb = BuilderTools.command(this, input, game, work, jobs);
        File log = new File(work, "gerar-codigo.log");
        BuildProgress bp = new BuildProgress();
        state.title = L.t("Decompilando o jogo…");
        try (PrintWriter lw = new PrintWriter(new FileOutputStream(log, true), true)) {
            lw.println("== " + new java.util.Date() + " ==");
            proc = pb.start();
            try (BufferedReader r = new BufferedReader(new InputStreamReader(proc.getInputStream(), StandardCharsets.UTF_8))) {
                String line;
                while ((line = r.readLine()) != null) {
                    lw.println(line);
                    if (bp.feed(line)) {
                        state.permille = bp.permille();
                        state.step = bp.stepIndex();
                        state.title = stepTitle(bp.step);
                    }
                    if (!line.startsWith("@@") && !line.trim().isEmpty()) state.detail = bp.lastLog;
                    notifyThrottled(nm);
                    if (state.cancel) {
                        proc.destroy();
                        break;
                    }
                }
            }
            int code = proc.waitFor();
            if (state.cancel) return L.t("Cancelado. Gerar de novo continua de onde parou.");
            if (bp.error != null) return bp.error;
            if (code != 0 || bp.result == null)
                return L.t("O gerador parou (código ") + code + "): " + bp.lastLog + "\n\n" + L.t("Registro: ") + log;
            return null;
        } catch (IOException e) {
            return L.t("Não foi possível iniciar o gerador: ") + e.getMessage();
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            return L.t("Cancelado.");
        } finally {
            proc = null;
        }
    }

    static String stepTitle(String step) {
        switch (step) {
            case "conferir": return L.t("Conferindo o executável…");
            case "catalogo": return L.t("Achando as funções do jogo…");
            case "lift": return L.t("Decompilando o executável (x86 para C)…");
            case "compilar": return L.t("Compilando o jogo decompilado…");
            case "ligar": return L.t("Ligando ao runtime…");
            case "instalar": return L.t("Instalando o jogo decompilado…");
            case "limpar": return L.t("Apagando os temporários…");
            case "fim": return L.t("Pronto");
            default: return L.t("Decompilando o jogo…");
        }
    }

    private String copy(Uri uri, File dst) {
        File tmp = new File(dst.getPath() + ".part");
        try (InputStream in = getContentResolver().openInputStream(uri); OutputStream out = new FileOutputStream(tmp)) {
            if (in == null) return L.t("Não foi possível abrir o arquivo escolhido.");
            byte[] buf = new byte[1 << 16];
            int r;
            while ((r = in.read(buf)) != -1) out.write(buf, 0, r);
        } catch (IOException | SecurityException e) {
            tmp.delete();
            return L.t("Não foi possível ler o arquivo escolhido: ") + e.getMessage();
        }
        dst.delete();
        if (!tmp.renameTo(dst)) return L.t("Não foi possível gravar ") + dst;
        return null;
    }

    private void notifyThrottled(NotificationManager nm) {
        long now = SystemClock.elapsedRealtime();
        if (nm == null || now - lastNotify < 1000) return;
        lastNotify = now;
        nm.notify(NOTIF_ID, notification());
    }

    private void finish(String error) {
        state.error = error;
        state.finished = true;
        state.running = false;
        if (wake != null && wake.isHeld()) wake.release();
        stopForeground(STOP_FOREGROUND_REMOVE);
        NotificationManager nm = getSystemService(NotificationManager.class);
        if (nm != null) {
            Notification.Builder b = new Notification.Builder(this, CHANNEL)
                    .setSmallIcon(error == null ? android.R.drawable.stat_sys_download_done : android.R.drawable.stat_notify_error)
                    .setContentTitle(error == null ? L.t("Jogo decompilado pronto") : L.t("Erro ao decompilar o jogo"))
                    .setContentText(error == null ? L.t("Toque para abrir.") : error)
                    .setContentIntent(openLauncher())
                    .setAutoCancel(true);
            nm.notify(NOTIF_ID + 1, b.build());
        }
        stopSelf();
    }

    private PendingIntent openLauncher() {
        Intent i = new Intent(this, LauncherActivity.class).addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP);
        return PendingIntent.getActivity(this, 1, i, PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
    }

    private Notification notification() {
        Notification.Builder b = new Notification.Builder(this, CHANNEL)
                .setSmallIcon(android.R.drawable.stat_sys_download)
                .setContentTitle(state.title + (state.permille > 0 ? " " + (state.permille / 10) + "%" : ""))
                .setContentText(state.detail)
                .setOnlyAlertOnce(true)
                .setOngoing(true)
                .setShowWhen(false)
                .setContentIntent(openLauncher());
        if (state.permille > 0) b.setProgress(1000, state.permille, false);
        else b.setProgress(0, 0, true);
        return b.build();
    }
}
