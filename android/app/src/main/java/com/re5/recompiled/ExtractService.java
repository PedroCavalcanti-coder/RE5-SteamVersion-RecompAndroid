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

import java.io.File;
import java.util.Locale;

/**
 * Extração do jogo num serviço em primeiro plano: antes rodava numa thread solta do launcher e o
 * Android a matava quando o app saía da tela (ou a activity era recriada), e a extração recomeçava.
 * Agora ela segue com o app fechado, mostra o progresso na notificação, e o launcher só lê
 * {@link #state}. A extração é retomável (ArchiveExtractor pula o que já está completo).
 */
public class ExtractService extends Service {
    private static final String CHANNEL = "re5_extract";
    private static final int NOTIF_ID = 5;
    private static final String EXTRA_URI = "uri", EXTRA_PATH = "path";

    /**
     * Estado lido pelo launcher (thread de UI) a cada 500 ms. Vive no processo, então reabrir o app
     * durante a extração mostra o progresso de onde está (o serviço não depende da activity).
     */
    public static final class State {
        public volatile boolean running, finished, reported;
        public volatile String detail = "", error, title = "";
        public volatile long files;
        /** Bytes, porcentagem, velocidade e tempo restante (um retrato só, lido sem trava). */
        public volatile ExtractProgress.Snap snap = ExtractProgress.Snap.NONE;
        public volatile Uri uri;
    }

    public static final State state = new State();

    private PowerManager.WakeLock wake;
    private long lastNotify;
    private final ExtractProgress.Rate rate = new ExtractProgress.Rate();
    private volatile boolean bytesInPhase;   // a fase informa bytes (senão cai na porcentagem do onProgress)

    public static boolean start(Context ctx, Uri uri, String directPath) {
        if (state.running || BuildService.state.running) return false;   // um trabalho pesado por vez
        state.running = true;
        state.finished = false;
        state.reported = false;
        state.error = null;
        state.detail = "";
        state.title = "";
        state.files = 0;
        state.snap = ExtractProgress.Snap.NONE;
        state.uri = uri;
        Intent i = new Intent(ctx, ExtractService.class);
        if (uri != null) i.putExtra(EXTRA_URI, uri.toString());
        if (directPath != null) i.putExtra(EXTRA_PATH, directPath);
        try {
            ctx.startForegroundService(i);
        } catch (RuntimeException e) {   // ex.: sistema nega serviço em primeiro plano com o app em segundo plano
            state.running = false;
            state.error = e.getMessage();
            return false;
        }
        return true;
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        NotificationManager nm = getSystemService(NotificationManager.class);
        if (nm != null && nm.getNotificationChannel(CHANNEL) == null)
            nm.createNotificationChannel(new NotificationChannel(CHANNEL, L.t("Extração do jogo"),
                    NotificationManager.IMPORTANCE_LOW));
        Notification n = notification(null, L.t("Preparando…"), ExtractProgress.Snap.NONE);
        if (Build.VERSION.SDK_INT >= 29) startForeground(NOTIF_ID, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_DATA_SYNC);
        else startForeground(NOTIF_ID, n);

        if (intent == null) {   // recriado pelo sistema sem pedido: nada a fazer
            finish(null);
            return START_NOT_STICKY;
        }
        PowerManager pm = getSystemService(PowerManager.class);
        if (pm != null) {
            wake = pm.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "re5:extract");
            wake.acquire(6 * 60 * 60 * 1000L);
        }
        String u = intent.getStringExtra(EXTRA_URI);
        Uri uri = u != null ? Uri.parse(u) : null;
        String path = intent.getStringExtra(EXTRA_PATH);
        File target = GameStorage.gameDir(this);
        new ArchiveExtractor().extractArchive(this, uri, path, target, new ArchiveExtractor.Callback() {
            @Override
            public void onProgress(String currentFile, long processedCount, int permille) {
                state.files = processedCount;
                state.detail = currentFile;
                if (!bytesInPhase && permille >= 0) {   // fase sem bytes: só a porcentagem
                    ExtractProgress.Snap s = state.snap;
                    state.snap = new ExtractProgress.Snap(s.done, s.total, permille, 0, -1);
                }
                notifyThrottled(nm, currentFile);
            }

            @Override
            public void onBytes(long done, long total) {
                bytesInPhase = true;
                state.snap = rate.update(SystemClock.elapsedRealtime(), done, total);
                notifyThrottled(nm, state.detail);
            }

            @Override
            public void onPhase(String title) {
                state.title = title;
                bytesInPhase = false;
                rate.reset();
                state.snap = ExtractProgress.Snap.NONE;
            }

            @Override
            public void onSuccess(int totalFiles, long totalBytes) {
                keepSave(target);
                finish(null);
            }

            @Override
            public void onError(String error) {
                keepSave(target);
                finish(error);
            }
        });
        return START_NOT_STICKY;
    }

    /** O arquivo do jogo pode trazer um save (a pasta do PC inteira). Com um save na pasta do jogador, vale o dela; o do arquivo
     *  fica em save_backup/. Antes de o serviço se dar por terminado: até lá o launcher não copia nada para a pasta. */
    private void keepSave(File game) {
        File ext = SaveSync.externalDir(this);
        if (ext == null || !SaveSync.hasAccess() || !GameFolders.conflict(game, ext)) return;
        try {
            GameFolders.use(game, ext, true);
        } catch (java.io.IOException e) {
            android.util.Log.e("RE5Extract", "save da pasta não voltou ao jogo", e);
        }
    }

    /** Notificação no máximo 1x/s (cada notify() é uma chamada ao sistema), com a mesma linha da tela. */
    private void notifyThrottled(NotificationManager nm, String file) {
        long now = SystemClock.elapsedRealtime();
        if (nm == null || now - lastNotify < 1000) return;
        lastNotify = now;
        nm.notify(NOTIF_ID, notification(state.title, file, state.snap));
    }

    private void finish(String error) {
        state.error = error;
        state.finished = true;
        state.running = false;
        if (wake != null && wake.isHeld()) wake.release();
        stopForeground(STOP_FOREGROUND_REMOVE);
        NotificationManager nm = getSystemService(NotificationManager.class);
        if (nm != null) {   // aviso final (fica até tocar)
            Notification.Builder b = new Notification.Builder(this, CHANNEL)
                    .setSmallIcon(error == null ? android.R.drawable.stat_sys_download_done : android.R.drawable.stat_notify_error)
                    .setContentTitle(error == null ? L.t("Jogo extraído") : L.t("Erro na extração"))
                    .setContentText(error == null ? L.t("Toque para abrir.") : error)
                    .setContentIntent(openLauncher())
                    .setAutoCancel(true);
            nm.notify(NOTIF_ID + 1, b.build());
        }
        stopSelf();
    }

    private PendingIntent openLauncher() {
        Intent i = new Intent(this, LauncherActivity.class).addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP);
        return PendingIntent.getActivity(this, 0, i, PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
    }

    private Notification notification(String phase, String file, ExtractProgress.Snap snap) {
        String line = ExtractProgress.summary(snap, Locale.getDefault(), L.t("restantes"));
        String title = phase != null && !phase.isEmpty() ? phase : L.t("Extraindo arquivos do jogo…");
        Notification.Builder b = new Notification.Builder(this, CHANNEL)
                .setSmallIcon(android.R.drawable.stat_sys_download)
                .setContentTitle(snap.determinate() ? title + " " + ExtractProgress.percent(snap.permille, Locale.getDefault()) : title)
                .setContentText(line.isEmpty() ? file : line)
                .setStyle(new Notification.BigTextStyle().bigText(line.isEmpty() ? file : line + (file == null || file.isEmpty() ? "" : "\n" + file)))
                .setOnlyAlertOnce(true)
                .setOngoing(true)
                .setShowWhen(false)
                .setContentIntent(openLauncher());
        if (snap.determinate()) b.setProgress(1000, snap.permille, false);
        else b.setProgress(0, 0, true);
        return b.build();
    }
}
