package com.re5.recompiled;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Intent;
import android.content.pm.FeatureInfo;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.Handler;
import android.os.Looper;
import android.provider.DocumentsContract;
import android.provider.Settings;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.WindowManager;
import android.widget.ArrayAdapter;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;
import android.content.SharedPreferences;
import android.widget.CheckBox;
import android.widget.EditText;
import android.widget.Spinner;
import java.io.BufferedReader;
import java.io.FileReader;
import java.io.FileWriter;

import androidx.documentfile.provider.DocumentFile;

import java.io.File;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Locale;

/**
 * Tela inicial (vertical): estado da instalação, importação/movimentação dos
 * arquivos do jogo e o botão de jogar. O jogo em si roda no GameActivity, deitado.
 */
public final class LauncherActivity extends Activity {
    private static final int REQUEST_ARCHIVE_PICK = 1001;
    private static final int REQUEST_CODE_PICK = 1005;     // zip do código gerado no PC (RE5Builder)
    private static final int REQUEST_EXE_PICK = 1006;      // re5dx9.clean.exe para gerar o código aqui (BuildService)
    private View moveToAppButton, savesCard;
    private volatile boolean codeReady;   // etapa 2, conferida fora da thread de UI
    private static final int REQUEST_SAVE_FOLDER = 1008;
    private static final int REQUEST_STORAGE_PERMISSION = 1002;
    private static final int REQUEST_NOTIFICATIONS = 1003;

    private static final int BG = 0xFF0A0B0D;
    private static final int SURFACE = 0xFF15171B;
    private static final int STROKE = 0xFF25282E;
    private static final int TEXT = 0xFFF1F1F1;
    private static final int TEXT_DIM = 0xFF9BA1A8;
    private static final int RED = 0xFFC8102E;
    private static final int RED_DARK = 0xFF7A0A1C;
    private static final int AMBER = 0xFFE8A33D;
    private static final int GREEN = 0xFF46B37F;

    private final Handler main = new Handler(Looper.getMainLooper());

    private TextView statusChip;
    private TextView rowState, rowSize, rowWhere, rowSaves, rowDevice, achievementsCount;
    private TextView summaryView;
    private View migrateCard, installCard, permCard, rarCleanCard, progressCard, filesActions, codeCard;
    private TextView codeState, progressCancel;
    private TextView migrateText, installRarButton, rarCleanText, progressTitle, progressDetail;
    private ProgressBar progressBar;
    private TextView progressPercent;
    private TextView playButton;
    private GradientDrawable playBackground;

    private boolean busy;
    private long gameSize = -1;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        L.init(this);
        getWindow().setStatusBarColor(Color.TRANSPARENT);
        getWindow().setNavigationBarColor(BG);
        setContentView(buildScreen());
    }

    /** O RecompLauncher abriu o app com esta tela já aberta: vale a sessão nova (RL_SESSION). */
    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
    }

    /** Girou a tela: refaz o layout (duas colunas na horizontal, uma só na vertical) e reaplica o estado. */
    @Override
    public void onConfigurationChanged(android.content.res.Configuration cfg) {
        super.onConfigurationChanged(cfg);
        setContentView(buildScreen());
        refresh();
        watchExtraction();
        watchBuild();
    }

    @Override
    protected void onPause() {
        main.removeCallbacks(extractPoll);   // tela fora de vista: sem timer; o serviço segue e o onResume religa
        main.removeCallbacks(buildPoll);
        super.onPause();
    }

    @Override
    protected void onResume() {
        super.onResume();
        dropLostFolder();
        refresh();
        watchExtraction();
        watchBuild();
        if (SaveSync.externalDir(this) != null && !ExtractService.state.running) new Thread(() -> SaveSync.push(this), "re5-save-push").start();   // o jogo pode ter gravado
        explainOnce();
        String launchedAt = GameSession.consumeLaunch(this);
        if (launchedAt != null) reportLastRun(launchedAt);
    }

    /** Uma vez por versão, antes de o jogador baixar ou copiar qualquer coisa: o que é preciso e por que compilar de novo. */
    private void explainOnce() {
        android.content.SharedPreferences p = getSharedPreferences(ControlsOptions.PREFS, MODE_PRIVATE);
        if (PackManager.RELEASE.equals(p.getString("aviso_versao", ""))) return;
        new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle(L.t("Antes de começar") + " · " + PackManager.RELEASE)
                .setMessage(L.t("Para jogar são precisas 3 coisas:")
                        + "\n\n1. " + L.t("Os arquivos do jogo (.zip, .rar ou .7z com a pasta nativePC_MT).")
                        + "\n2. " + L.t("O executável limpo da sua cópia (re5dx9.clean.exe). Só os arquivos do jogo não bastam: sem ele não dá para compilar nem jogar.")
                        + "\n3. " + L.t("Uma pasta para os saves.")
                        + "\n\n" + L.t("Atualizou o app? Compile o jogo de novo.") + " " + L.t("Toda versão nova do app precisa compilar o jogo de novo: é no código compilado que ficam as correções. Muita gente usou o código da versão antiga no app novo, e os erros já corrigidos continuaram.")
                        + "\n\n" + L.t("Seus saves e os arquivos do jogo continuam no lugar: só esta etapa precisa ser refeita."))
                .setPositiveButton(L.t("Entendi"), (d, w) -> p.edit().putString("aviso_versao", PackManager.RELEASE).apply())
                .setCancelable(false).show();
    }

    // ------------------------------------------------------------------ estado

    private boolean hasStoragePermission() {
        if (Build.VERSION.SDK_INT >= 30) return Environment.isExternalStorageManager();
        return checkSelfPermission(Manifest.permission.READ_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED
                && checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED;
    }

    /** A pasta do jogador não tem mais o jogo (apagada, ou só com o save): volta à do app, levando o save que restar.
     *  Só com o acesso concedido: sem ele não dá para saber, e a escolha fica. */
    private void dropLostFolder() {
        if (busy || !hasStoragePermission() || !GameStorage.isCustom(this) || ExtractService.state.running) return;
        File old = GameStorage.gameDir(this);
        if (GameStorage.hasData(old)) return;
        try {
            GameFolders.carrySave(old, GameStorage.appDir(this));
            GameStorage.setGameDir(this, null);
        } catch (java.io.IOException e) {
            alert(L.t("Não consegui copiar os saves"), String.valueOf(e.getMessage()));   // sem copiar, não troca de pasta
        }
    }

    private void refresh() {
        File dir = GameStorage.gameDir(this);
        boolean installed = GameStorage.isInstalled(this, dir);
        boolean perm = hasStoragePermission();
        File legacy = GameStorage.legacyDir();
        boolean legacyData = perm && !legacy.equals(dir) && GameStorage.hasData(legacy);
        File rar = GameStorage.downloadedRar(this);
        boolean rarExists = perm && rar.isFile();

        if (achievementsCount != null) {
            int got = Achievements.unlockedCount(Achievements.unlocked(dir));
            achievementsCount.setText(got + "/" + Achievements.count() + " " + L.t("desbloqueadas"));
        }
        rowState.setText(installed ? L.t("Instalados") : L.t("Não instalados"));
        rowState.setTextColor(installed ? GREEN : AMBER);
        rowWhere.setText(GameStorage.isCustom(this) ? GameStorage.shortPath(dir) + "\n" + L.t("Sua pasta: fica no aparelho ao desinstalar")
                : L.t("Pasta do app — apagada junto ao desinstalar"));
        moveToAppButton.setVisibility(GameStorage.isCustom(this) ? View.VISIBLE : View.GONE);
        File saves = SaveSync.externalDir(this);
        rowSaves.setText(saves != null ? GameStorage.shortPath(saves) + "\n" + L.t("Sua pasta: fica no aparelho ao desinstalar")
                : L.t("Junto dos arquivos do jogo"));
        rowDevice.setText(Build.MANUFACTURER.substring(0, 1).toUpperCase(Locale.ROOT) + Build.MANUFACTURER.substring(1)
                + " " + Build.MODEL + L.t(" · Android ") + Build.VERSION.RELEASE + " · " + vulkanVersion()
                + (localIpv4().isEmpty() ? "" : "\nIP: " + localIpv4()));
        filesActions.setVisibility(GameStorage.hasData(dir) ? View.VISIBLE : View.GONE);
        updateSize(dir);
        updateSummary();

        migrateCard.setVisibility(legacyData && !busy ? View.VISIBLE : View.GONE);
        if (legacyData) {
            migrateText.setText(L.t("Os arquivos estão em ") + legacy.getAbsolutePath()
                    + L.t(", fora da pasta do app: o Android não os conta no tamanho do app nem os apaga ao ")
                    + L.t("desinstalar. Mova-os para a pasta do app (não precisa de espaço extra)."));
        }

        installCard.setVisibility(!installed && !legacyData && !busy ? View.VISIBLE : View.GONE);
        installRarButton.setVisibility(rarExists ? View.VISIBLE : View.GONE);
        if (rarExists) installRarButton.setText(L.t("Extrair ") + GameStorage.shortPath(rar) + " (" + GameStorage.formatSize(rar.length()) + ")");

        // Código do jogo (zip gerado no PC): sempre à mostra fora da extração, com o estado dele
        new Thread(() -> {   // confere SHA-256 fora da thread de UI
            boolean ready = PackManager.codeReady(this, dir);
            String desc = ready && PackManager.read(dir) == null ? L.t("Pronto (já vem neste app)") : PackManager.describe(dir, new boolean[1]);
            main.post(() -> {
                codeReady = ready;
                codeState.setText(desc);
                codeState.setTextColor(ready ? GREEN : AMBER);
                refreshPlay(installed);
            });
        }, "re5-code-state").start();
        codeCard.setVisibility(!busy ? View.VISIBLE : View.GONE);

        permCard.setVisibility(!perm && !installed && !busy ? View.VISIBLE : View.GONE);

        rarCleanCard.setVisibility(installed && rarExists && !busy ? View.VISIBLE : View.GONE);
        if (rarExists) rarCleanText.setText(GameStorage.shortPath(rar) + L.t(" ainda ocupa ") + GameStorage.formatSize(rar.length())
                + L.t(". O jogo já está instalado; pode apagar."));

        savesCard.setVisibility(!SaveSync.ready(this) && !busy ? View.VISIBLE : View.GONE);
        refreshPlay(installed);
    }

    /** Jogar só com as três etapas: arquivos do jogo, executável limpo compilado e pasta dos saves. */
    private void refreshPlay(boolean installed) {
        int missing = (installed ? 0 : 1) + (codeReady ? 0 : 1) + (SaveSync.ready(this) ? 0 : 1);
        boolean ready = missing == 0 && !busy;
        playButton.setEnabled(ready);
        playButton.setBackground(ready ? playBackground : flat(SURFACE_2, 14));
        playButton.setTextColor(ready ? Color.WHITE : 0xFF5C6168);
        if (busy) setChip(L.t("TRABALHANDO…"), AMBER);
        else if (missing == 0) setChip(L.t("PRONTO"), GREEN);
        else setChip(L.t("ETAPAS PRONTAS") + ": " + (3 - missing) + "/3", AMBER);
    }

    private long sizeAt;
    private boolean sizeBusy;

    private void updateSize(File dir) {
        rowSize.setText(gameSize < 0 ? L.t("calculando…") : GameStorage.formatSize(gameSize));
        // Percorrer o jogo todo (dezenas de milhares de arquivos) a cada refresh() disputava a E/S com a própria tela:
        // uma varredura por vez, e só de novo se o tamanho for desconhecido ou tiver mais de 1 minuto.
        long now = android.os.SystemClock.elapsedRealtime();
        if (sizeBusy || (gameSize >= 0 && now - sizeAt < 60_000)) return;
        sizeBusy = true;
        new Thread(() -> {
            long s = GameStorage.sizeOf(dir);
            main.post(() -> {
                gameSize = s;
                sizeAt = android.os.SystemClock.elapsedRealtime();
                sizeBusy = false;
                rowSize.setText(s == 0 ? "—" : GameStorage.formatSize(s));
            });
        }, "re5-size").start();
    }

    private String vulkanVersion() {
        for (FeatureInfo fi : getPackageManager().getSystemAvailableFeatures()) {
            if (PackageManager.FEATURE_VULKAN_HARDWARE_VERSION.equals(fi.name)) {
                return "Vulkan " + (fi.version >>> 22) + "." + ((fi.version >> 12) & 0x3FF);
            }
        }
        return L.t("sem Vulkan");
    }

    private void setChip(String text, int color) {
        statusChip.setText("●  " + text);
        statusChip.setTextColor(color);
        statusChip.setBackground(pill((color & 0x00FFFFFF) | 0x26000000, (color & 0x00FFFFFF) | 0x80000000));
    }

    private void setBusy(boolean b, String title) {
        if (!b) gameSize = -1;   // terminou uma extração, cópia ou exclusão: o tamanho mudou
        busy = b;
        if (b) {
            getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
            progressTitle.setText(title);
            progressDetail.setText("");
            progressPercent.setText("");
            progressBar.setIndeterminate(true);
            progressCancel.setVisibility(BuildService.state.running ? View.VISIBLE : View.GONE);
        } else {
            getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        }
        progressCard.setVisibility(b ? View.VISIBLE : View.GONE);
        refresh();
    }

    // ------------------------------------------------------------------ ações

    private void launchGame() {
        if (!SaveSync.ready(this)) {   // a pasta pode ter sido apagada, ou o acesso retirado, com a tela aberta
            refresh();
            return;
        }
        if (ModInstaller.busy()) {
            Toast.makeText(this, L.t("Espere: os arquivos dos mods ainda estão sendo passados."), Toast.LENGTH_SHORT).show();
            return;
        }
        // Conferir se há mod a passar para o jogo percorre os arquivos dos mods ligados (segundos com a dublagem):
        // fora da thread de UI, com uma janela só quando há mod ligado.
        boolean anyEnabled = false;
        for (ModManager.Mod m : ModManager.list(this)) anyEnabled |= m.enabled;
        final ModProgressDialog check = anyEnabled ? new ModProgressDialog(this, L.t("Conferindo os mods…")) : null;
        if (check != null) check.indeterminate();
        ModInstaller.pendingAsync(this, pending -> {
            if (check != null) check.dismiss();
            main.post(() -> {
                if (isFinishing() || isDestroyed()) return;
                if (pending) applyModsThenLaunch(); else launchGameChecked();
            });
        });
    }

    /** Mod ligado que ainda não está no jogo: passa antes de abrir, com a barra. */
    private void applyModsThenLaunch() {
        ModProgressDialog pd = new ModProgressDialog(this, L.t("Passando os arquivos do mod para o jogo…"));
        ModInstaller.apply(this, new ModInstaller.Callback() {
            @Override public void onProgress(String title, int permille, String file) { pd.update(title, permille, file); }
            @Override public void onDone(String error) {
                pd.dismiss();
                main.post(() -> {
                    if (error != null) Toast.makeText(LauncherActivity.this, error, Toast.LENGTH_LONG).show();
                    else launchGameChecked();
                });
            }
        });
    }

    private void launchGameChecked() {
        File dir = GameStorage.gameDir(this);
        new Thread(() -> {   /* extração opcional do asset de teste + hash de 16 MB fora da thread de UI */
            SaveSync.pull(this);   // pasta externa de saves (se escolhida): traz o que for mais novo antes de jogar
            GameStorage.provisionCleanFromAssets(this, dir);
            String data = GameCheck.messageOrNull(dir);    // dados do jogo primeiro: a mensagem diz o que falta
            String err = data != null ? data : GameStorage.checkCleanExe(dir);
            if (err == null) err = PackManager.prepare(this, dir);   // copia o libre5.so do pacote do PC para a área interna
            final String fErr = err;
            final String fTitle = data != null ? L.t("Jogo incompleto") : L.t("Executável do jogo");
            main.post(() -> {
                if (fErr == null) startGame(dir);
                else new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                        .setTitle(fTitle)
                        .setMessage(fErr)
                        .setPositiveButton(L.t("Fechar"), null)
                        .show();
            });
        }, "re5-exe-check").start();
    }

    private void startGame(File dir) {
        GameSession.markStarted(this);
        Intent intent = new Intent(this, GameActivity.class);
        intent.putExtra("GAME_DIR", dir.getAbsolutePath());
        // Aberto pelo RecompLauncher: as conquistas (rl_achievements) leem a sessão do intent do GameActivity
        for (String k : new String[]{"RL_SESSION", "RECOMPLAUNCHER"}) {
            String v = getIntent().getStringExtra(k);
            if (v != null) intent.putExtra(k, v);
        }
        intent.putExtra("LAUNCH_ID", Long.toString(System.currentTimeMillis()) + "-" + System.nanoTime());
        // O jogo abre na mesma tela do launcher (ex.: a tela externa do Z Flip, aberta por um
        // mod/MultiStar): sem isso o Android manda a activity nova para a tela principal.
        android.app.ActivityOptions opts = android.app.ActivityOptions.makeBasic();
        if (getDisplay() != null) opts.setLaunchDisplayId(getDisplay().getDisplayId());
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        startActivity(intent, opts.toBundle());
    }

    private void reportLastRun(String since) {
        new Thread(() -> {
            String log = GameSession.readRecentLog(since, 200);
            String error = GameSession.findError(log);
            if (error == null) return;
            main.post(() -> new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                    .setTitle(L.t("O jogo fechou com erro"))
                    .setMessage(error + L.t("\n\nO registro completo pode ser copiado para enviar a quem desenvolve."))
                    .setPositiveButton(L.t("Copiar registro"), (d, w) -> copyToClipboard(log))
                    .setNegativeButton(L.t("Fechar"), null)
                    .show());
        }, "re5-crashlog").start();
    }

    private void copyToClipboard(String text) {
        ClipboardManager cm = (ClipboardManager) getSystemService(CLIPBOARD_SERVICE);
        if (cm != null) {
            cm.setPrimaryClip(ClipData.newPlainText("RE5", text));
            Toast.makeText(this, L.t("Registro copiado."), Toast.LENGTH_SHORT).show();
        }
    }

    private void requestStorageAccess() {
        if (Build.VERSION.SDK_INT >= 30) {
            try {
                startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                        Uri.parse("package:" + getPackageName())));
            } catch (ActivityNotFoundException e) {
                startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
            }
        } else {
            requestPermissions(new String[]{
                    Manifest.permission.READ_EXTERNAL_STORAGE, Manifest.permission.WRITE_EXTERNAL_STORAGE
            }, REQUEST_STORAGE_PERMISSION);
        }
    }

    /** Pasta do jogo ou dos saves escolhida pelo jogador: precisa do acesso a todos os arquivos. */
    private void pickFolder(int request) {
        if (busy) return;
        if (!hasStoragePermission()) {
            Toast.makeText(this, L.t("Permita o acesso a todos os arquivos para usar uma pasta externa."), Toast.LENGTH_LONG).show();
            requestStorageAccess();
            return;
        }
        try {
            startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), request);
        } catch (ActivityNotFoundException e) {
            Toast.makeText(this, L.t("Não achei um seletor de arquivos."), Toast.LENGTH_LONG).show();
        }
    }

    /** Jogo na pasta do app some ao desinstalar: pede uma pasta separada para os saves. */
    private void offerSaveFolder() {
        if (SaveSync.externalDir(this) != null || GameStorage.isCustom(this)) return;
        new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle(L.t("Onde guardar os saves?"))
                .setMessage(L.t("Escolha uma pasta sua. O jogo fica na pasta do app e é apagado ao desinstalar; os saves ficam nessa pasta e voltam sozinhos."))
                .setPositiveButton(L.t("Escolher a pasta dos saves…"), (d, w) -> pickFolder(REQUEST_SAVE_FOLDER))
                .setNegativeButton(L.t("Agora não"), null)
                .show();
    }

    /** Traz o jogo de uma pasta do jogador para a do app (sem espaço extra: arquivo por arquivo). */
    private void confirmMoveToApp() {
        File old = GameStorage.gameDir(this), app = GameStorage.appDir(this);
        if (busy || !GameStorage.isCustom(this)) return;
        if (!GameStorage.hasData(old)) { alert(L.t("Pasta"), L.t("Não consegui usar essa pasta.")); return; }
        new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle(L.t("Mover o jogo para a pasta do app?"))
                .setMessage(L.t("Não precisa de espaço extra. Nela o jogo é apagado ao desinstalar, então escolha também uma pasta para os saves."))
                .setPositiveButton(L.t("Mover"), (d, w) -> switchGameFolder(old, app, true))
                .setNegativeButton(L.t("Cancelar"), null)
                .show();
    }

    private void switchGameFolder(File old, File dir, boolean move) {
        setBusy(true, move ? (dir.equals(GameStorage.appDir(this)) ? L.t("Movendo arquivos para a pasta do app…") : L.t("Movendo o jogo para a sua pasta…")) : L.t("Trocando a pasta do jogo…"));
        new Thread(() -> {
            String err = null;
            try {
                if (!dir.isDirectory() && !dir.mkdirs()) throw new java.io.IOException(L.t("não foi possível criar ") + dir);
                if (move) GameStorage.moveTree(old, dir, (file, done, total) -> main.post(() -> showProgress(file, done, total)));
                else GameFolders.carrySave(old, dir);
                GameStorage.setGameDir(this, dir.equals(GameStorage.appDir(this)) ? null : dir);
            } catch (Exception e) {
                err = String.valueOf(e.getMessage());
            }
            String finalErr = err;
            main.post(() -> {
                setBusy(false, null);
                if (finalErr != null) alert(L.t("Não consegui usar essa pasta."), finalErr
                        + (move ? "\n\n" + L.t("Nada foi perdido: escolha a mesma pasta de novo para continuar.") : ""));
                else {
                    Toast.makeText(this, GameStorage.hasData(dir) ? L.t("Pasta escolhida: ") + dir.getAbsolutePath()
                            : L.t("Pasta vazia: o jogo será instalado nela."), Toast.LENGTH_LONG).show();
                    if (move) offerSaveFolder();
                }
            });
        }, "re5-game-folder").start();
    }

    private void migrateLegacy() {
        File from = GameStorage.legacyDir();
        File to = GameStorage.gameDir(this);
        setBusy(true, L.t("Movendo arquivos para a pasta do app…"));
        new Thread(() -> {
            String err = null;
            try {
                GameStorage.moveTree(from, to, (file, done, total) -> main.post(() -> showProgress(file, done, total)));
            } catch (Exception e) {
                err = e.getMessage();
            }
            String finalErr = err;
            main.post(() -> {
                setBusy(false, null);
                if (finalErr != null) {
                    alert(L.t("Não foi possível mover tudo"), finalErr
                            + L.t("\n\nO que já foi movido está na pasta do app; toque em mover de novo para continuar."));
                } else {
                    Toast.makeText(this, L.t("Arquivos movidos para a pasta do app."), Toast.LENGTH_LONG).show();
                }
            });
        }, "re5-move").start();
    }

    private void showProgress(String file, long done, long total) {
        int pm = total > 0 ? (int) Math.min(1000, done * 1000 / total) : 0;
        progressBar.setIndeterminate(false);
        progressBar.setMax(1000);
        progressBar.setProgress(pm, true);
        setIfChanged(progressPercent, total > 0 ? ExtractProgress.percent(pm, Locale.getDefault()) : "");
        setIfChanged(progressDetail, GameStorage.formatSize(done) + L.t(" de ") + GameStorage.formatSize(total) + "\n" + file);
    }

    private static void setIfChanged(TextView v, CharSequence t) {
        if (!t.toString().contentEquals(v.getText())) v.setText(t);   // evita relayout à toa a cada tique
    }

    /** Mostra o retrato do serviço: barra, %, "1,2 / 14,5 GB", velocidade, tempo restante e arquivo atual. */
    private void showExtraction(ExtractService.State st) {
        ExtractProgress.Snap sn = st.snap;
        Locale loc = Locale.getDefault();
        if (sn.determinate()) {
            if (progressBar.isIndeterminate()) progressBar.setIndeterminate(false);
            progressBar.setMax(1000);
            progressBar.setProgress(sn.permille, true);
        } else if (!progressBar.isIndeterminate()) {
            progressBar.setIndeterminate(true);
        }
        setIfChanged(progressPercent, ExtractProgress.percent(sn.permille, loc));
        if (st.title != null && !st.title.isEmpty()) setIfChanged(progressTitle, st.title);

        StringBuilder d = new StringBuilder();
        if (sn.done >= 0) d.append(ExtractProgress.sizes(sn.done, sn.total, loc));
        if (sn.total > 0) {
            String sp = ExtractProgress.speed(sn.bytesPerSec, loc), eta = ExtractProgress.eta(sn.etaSec);
            d.append('\n');
            if (sp.isEmpty() || eta.isEmpty()) d.append(L.t("calculando velocidade…"));
            else d.append(sp).append(" · ").append(eta).append(' ').append(L.t("restantes"));
        }
        String file = st.detail == null ? "" : st.detail;
        if (st.files > 0 || !file.isEmpty()) {
            d.append('\n');
            if (st.files > 0) d.append(st.files).append(' ').append(L.t("arquivos")).append(file.isEmpty() ? "" : " · ");
            d.append(file);
        }
        setIfChanged(progressDetail, d);
    }

    private void openArchivePicker() {
        if (!hasStoragePermission()) {   // sem ele o app não lê o .rar direto, e copiar antes dobraria o espaço
            Toast.makeText(this, L.t("Permita o acesso a todos os arquivos para extrair direto do arquivo, sem copiar."), Toast.LENGTH_LONG).show();
            requestStorageAccess();
            return;
        }
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        startActivityForResult(intent, REQUEST_ARCHIVE_PICK);
    }

    /** O zip do código gerado no PC: pequeno, extraído na pasta do jogo pelo mesmo serviço do jogo. */
    private void openCodePicker() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        startActivityForResult(intent, REQUEST_CODE_PICK);
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if ((requestCode == REQUEST_ARCHIVE_PICK || requestCode == REQUEST_CODE_PICK) && resultCode == RESULT_OK
                && data != null && data.getData() != null) {
            try {   // o serviço lê o arquivo mesmo depois que esta activity some
                getContentResolver().takePersistableUriPermission(data.getData(), Intent.FLAG_GRANT_READ_URI_PERMISSION);
            } catch (SecurityException ignored) {
            }
            Uri uri = data.getData();
            startExtraction(uri, GameStorage.pathFromDocument(this, uri));   // com o caminho, extrai sem copiar o arquivo antes
        }
        if (requestCode == REQUEST_SAVE_FOLDER && resultCode == RESULT_OK
                && data != null && data.getData() != null) {
            File picked = SaveSync.pathFromTree(data.getData());
            if (picked == null || !picked.isDirectory()) alert(L.t("Pasta"), L.t("Não consegui usar essa pasta."));
            else SaveSync.choose(this, picked, this::refresh);
        }
        if (requestCode == REQUEST_EXE_PICK && resultCode == RESULT_OK && data != null && data.getData() != null)
            startBuild(data.getData());
        if (requestCode == REQUEST_SETTINGS && resultCode == RESULT_OK && data != null
                && data.getBooleanExtra(SettingsActivity.RESULT_OPEN_LAN, false)) {
            showLanDialog();
        }
    }

    private void startExtraction(Uri uri, String directPath) {
        if (Build.VERSION.SDK_INT >= 33
                && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED)
            requestPermissions(new String[]{Manifest.permission.POST_NOTIFICATIONS}, REQUEST_NOTIFICATIONS);
        if (!ExtractService.start(this, uri, directPath)) {
            String err = ExtractService.state.error;
            if (ExtractService.state.running || err == null)
                Toast.makeText(this, L.t("A extração já está em andamento."), Toast.LENGTH_SHORT).show();
            else
                alert(L.t("Erro na extração"), err);
        }
        watchExtraction();
    }

    /** Mostra o progresso do ExtractService (que segue com o app fora da tela) e o resultado uma vez. */
    private final Runnable extractPoll = new Runnable() {
        @Override
        public void run() {
            ExtractService.State st = ExtractService.state;
            if (st.running) {
                if (!busy) setBusy(true, L.t("Extraindo arquivos do jogo…"));
                showExtraction(st);
                main.postDelayed(this, 400);
                return;
            }
            if (st.finished && !st.reported) {
                st.reported = true;
                onExtractionDone(st.uri, st.error);
            } else if (busy && !st.running) {
                setBusy(false, null);
            }
        }
    };

    private void watchExtraction() {
        main.removeCallbacks(extractPoll);
        ExtractService.State st = ExtractService.state;
        if (st.running || (st.finished && !st.reported)) main.post(extractPoll);
    }

    private void onExtractionDone(Uri uri, String error) {
        gameSize = -1;
        setBusy(false, null);
        File target = GameStorage.gameDir(this);
        if (error != null) {
            alert(L.t("Erro na extração"), error + L.t("\n\nToque em extrair de novo: o que já foi extraído é aproveitado."));
        } else {
            new Thread(() -> {   // conta os .arc e confere as pastas fora da thread de UI
                GameCheck.Result r = GameCheck.check(target);
                boolean codeOnly = !r.hasData && PackManager.read(target) != null;   // era o zip do código do PC
                String problem = codeOnly ? null : GameCheck.messageOrNull(target);
                main.post(() -> {
                    if (codeOnly) {
                        Toast.makeText(this, L.t("Jogo decompilado importado."), Toast.LENGTH_LONG).show();
                        if (uri != null) offerDeleteArchive(uri);
                    } else if (problem == null) {
                        Toast.makeText(this, L.t("Jogo instalado."), Toast.LENGTH_LONG).show();
                        if (uri != null) offerDeleteArchive(uri);
                        offerSaveFolder();
                    } else {
                        alert(r.hasData ? L.t("Jogo incompleto") : L.t("Arquivo sem os dados do jogo"), problem);
                    }
                    refresh();
                });
            }, "re5-game-check").start();
        }
    }

    private void offerDeleteArchive(Uri uri) {
        new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle(L.t("Apagar o arquivo compactado?"))
                .setMessage(L.t("O jogo já foi extraído para a pasta do app. O arquivo original não é mais necessário."))
                .setPositiveButton(L.t("Apagar"), (d, w) -> {
                    boolean ok = false;
                    try {
                        if (DocumentsContract.isDocumentUri(this, uri)) {
                            ok = DocumentsContract.deleteDocument(getContentResolver(), uri);
                        } else {
                            DocumentFile df = DocumentFile.fromSingleUri(this, uri);
                            ok = df != null && df.delete();
                        }
                    } catch (Exception ignored) {
                    }
                    Toast.makeText(this, ok ? L.t("Arquivo apagado.") : L.t("Não foi possível apagar."), Toast.LENGTH_SHORT).show();
                    refresh();
                })
                .setNegativeButton(L.t("Manter"), null)
                .show();
    }

    private void confirmDeleteRar() {
        File rar = GameStorage.downloadedRar(this);
        new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle(L.t("Apagar ") + GameStorage.shortPath(rar) + "?")
                .setMessage(L.t("Libera ") + GameStorage.formatSize(rar.length()) + L.t(". O jogo instalado não é afetado."))
                .setPositiveButton(L.t("Apagar"), (d, w) -> {
                    Toast.makeText(this, rar.delete() ? L.t("game.rar apagado.") : L.t("Não foi possível apagar."),
                            Toast.LENGTH_SHORT).show();
                    refresh();
                })
                .setNegativeButton(L.t("Cancelar"), null)
                .show();
    }

    private void confirmDeleteGame() {
        File dir = GameStorage.gameDir(this);
        if (GameStorage.isCustom(this)) {   // pasta do jogador: o app nunca a apaga
            new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                    .setTitle(L.t("Parar de usar essa pasta?"))
                    .setMessage(L.t("O app volta à pasta dele. Nada é apagado: para liberar espaço, apague a pasta pelo app Arquivos.") + "\n\n" + dir.getAbsolutePath())
                    .setPositiveButton(L.t("Parar de usar"), (d, w) -> {
                        GameStorage.setGameDir(this, null);
                        gameSize = -1;
                        refresh();
                    })
                    .setNegativeButton(L.t("Cancelar"), null)
                    .show();
            return;
        }
        new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle(L.t("Apagar os arquivos do jogo?"))
                .setMessage(L.t("Remove ") + (gameSize > 0 ? GameStorage.formatSize(gameSize) + " " : "")
                        + L.t("da pasta do app, inclusive saves. Para jogar de novo será preciso importar o jogo outra vez."))
                .setPositiveButton(L.t("Apagar tudo"), (d, w) -> {
                    setBusy(true, L.t("Apagando arquivos do jogo…"));
                    new Thread(() -> {
                        GameStorage.deleteTree(dir);
                        main.post(() -> {
                            gameSize = -1;
                            setBusy(false, null);
                        });
                    }, "re5-delete").start();
                })
                .setNegativeButton(L.t("Cancelar"), null)
                .show();
    }

    /** Abre a pasta do jogo no app Arquivos (via GameFilesProvider). */
    private void openInFilesApp() {
        Uri root = DocumentsContract.buildRootUri(GameFilesProvider.AUTHORITY, GameFilesProvider.ROOT_ID);
        Uri dirDoc = DocumentsContract.buildDocumentUri(GameFilesProvider.AUTHORITY, GameFilesProvider.ROOT_DOC_ID);
        Intent[] attempts = {
                new Intent(Intent.ACTION_VIEW).setDataAndType(root, DocumentsContract.Root.MIME_TYPE_ITEM),
                new Intent(Intent.ACTION_VIEW).setDataAndType(dirDoc, DocumentsContract.Document.MIME_TYPE_DIR),
                new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE).putExtra(DocumentsContract.EXTRA_INITIAL_URI, dirDoc),
        };
        for (Intent i : attempts) {
            try {
                i.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
                startActivity(i);
                return;
            } catch (ActivityNotFoundException | SecurityException ignored) {
            }
        }
        Toast.makeText(this, L.t("Nenhum app de arquivos disponível."), Toast.LENGTH_SHORT).show();
    }

    /** Navegador simples dentro do próprio app. */
    private void browse(File dir) {
        File base = GameStorage.gameDir(this);
        File[] children = dir.listFiles();
        List<File> entries = new ArrayList<>(children != null ? Arrays.asList(children) : new ArrayList<>());
        entries.sort((a, b) -> a.isDirectory() != b.isDirectory()
                ? (a.isDirectory() ? -1 : 1) : a.getName().compareToIgnoreCase(b.getName()));
        List<String> labels = new ArrayList<>();
        boolean atRoot = dir.equals(base);
        if (!atRoot) labels.add("⬑  ..");
        for (File f : entries) {
            labels.add(f.isDirectory() ? "▸  " + f.getName() + "/" : "    " + f.getName() + "   " + GameStorage.formatSize(f.length()));
        }
        String rel = atRoot ? "" : dir.getAbsolutePath().substring(base.getAbsolutePath().length());
        new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle("game" + rel)
                .setAdapter(new ArrayAdapter<>(this, android.R.layout.simple_list_item_1, labels), (d, which) -> {
                    if (!atRoot && which == 0) {
                        browse(dir.getParentFile());
                        return;
                    }
                    File f = entries.get(atRoot ? which : which - 1);
                    if (f.isDirectory()) browse(f);
                    else browse(dir);
                })
                .setNeutralButton(L.t("App Arquivos"), (d, w) -> openInFilesApp())
                .setNegativeButton(L.t("Fechar"), null)
                .show();
    }

    // ------------------------------------------------------------------ gerar o código no celular

    /** Explica o que é o re5dx9.clean.exe e o que a geração custa, antes de pedir o arquivo. */
    private void confirmBuild() {
        if (ExtractService.state.running) {
            Toast.makeText(this, L.t("Espere a extração terminar."), Toast.LENGTH_SHORT).show();
            return;
        }
        String msg = L.t("O port roda a decompilação do executável limpo da sua cópia original: o app decompila o re5dx9.clean.exe aqui e compila o resultado para o celular. O re5dx9.clean.exe é o executável do Resident Evil 5 da Steam sem a proteção de cópia. O app não remove essa proteção e não indica como fazer isso.")
                + "\n\n" + L.t("Toda versão nova do app precisa compilar o jogo de novo: é no código compilado que ficam as correções. Muita gente usou o código da versão antiga no app novo, e os erros já corrigidos continuaram.")
                + "\n\n" + L.t("A geração leva tempo (pode passar de uma hora), usa uns 4 GB livres enquanto roda e esquenta o aparelho: deixe-o na tomada. Pode sair do app; o progresso fica na notificação.");
        AlertDialog.Builder b = new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle(L.t("Decompilar o jogo no celular"))
                .setMessage(msg)
                .setPositiveButton(L.t("Escolher o re5dx9.clean.exe…"), (d, w) -> openExePicker())
                .setNegativeButton(L.t("Cancelar"), null);
        if (BuildService.hasPartial(this))
            b.setNeutralButton(L.t("Continuar a anterior"), (d, w) -> startBuild(null));
        b.show();
    }

    private void openExePicker() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        startActivityForResult(intent, REQUEST_EXE_PICK);
    }

    private void startBuild(Uri exe) {
        if (Build.VERSION.SDK_INT >= 33
                && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED)
            requestPermissions(new String[]{Manifest.permission.POST_NOTIFICATIONS}, REQUEST_NOTIFICATIONS);
        if (!BuildService.start(this, exe)) {
            String err = BuildService.state.error;
            if (BuildService.state.running || err == null)
                Toast.makeText(this, L.t("Já há um trabalho em andamento."), Toast.LENGTH_SHORT).show();
            else
                alert(L.t("Erro ao decompilar o jogo"), err);
        }
        watchBuild();
    }

    private final Runnable buildPoll = new Runnable() {
        @Override
        public void run() {
            BuildService.State st = BuildService.state;
            if (st.running) {
                if (!busy) setBusy(true, st.title);
                progressCancel.setVisibility(View.VISIBLE);
                setIfChanged(progressTitle, st.step > 0
                        ? st.title + "  (" + st.step + "/" + BuildProgress.STEPS.length + ")" : st.title);
                if (st.permille > 0) {
                    progressBar.setIndeterminate(false);
                    progressBar.setProgress(st.permille);
                    setIfChanged(progressPercent, (st.permille / 10) + "%");
                }
                long min = (android.os.SystemClock.elapsedRealtime() - st.startedAt) / 60000;
                setIfChanged(progressDetail, st.detail + "\n" + min + " " + L.t("min decorridos"));
                main.postDelayed(this, 1000);
                return;
            }
            if (st.finished && !st.reported) {
                st.reported = true;
                setBusy(false, null);
                if (st.error != null) alert(L.t("Erro ao decompilar o jogo"), st.error);
                else Toast.makeText(LauncherActivity.this, L.t("Jogo decompilado pronto."), Toast.LENGTH_LONG).show();
            } else if (busy && !ExtractService.state.running) {
                setBusy(false, null);
            }
        }
    };

    private void watchBuild() {
        main.removeCallbacks(buildPoll);
        BuildService.State st = BuildService.state;
        if (st.running || (st.finished && !st.reported)) main.post(buildPoll);
    }

    private void alert(String title, String msg) {
        new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle(title).setMessage(msg).setPositiveButton(L.t("OK"), null).show();
    }

    // ------------------------------------------------------------------ layout

    private View buildScreen() {
        final boolean land = getResources().getConfiguration().orientation
                == android.content.res.Configuration.ORIENTATION_LANDSCAPE;
        FrameLayout root = new FrameLayout(this);
        root.setBackgroundColor(BG);

        // JOGAR: no vertical fica fixo embaixo; na horizontal vai no painel da capa.
        playButton = button(L.t("JOGAR"), RED, Color.WHITE, v -> launchGame());
        playButton.setTextSize(TypedValue.COMPLEX_UNIT_SP, 18);
        playButton.setLetterSpacing(0.2f);
        playBackground = new GradientDrawable(GradientDrawable.Orientation.LEFT_RIGHT, new int[]{RED, RED_DARK});
        playBackground.setCornerRadius(dp(14));

        // Capa
        FrameLayout hero = new FrameLayout(this);
        ImageView cover = new ImageView(this);
        cover.setImageResource(R.drawable.re5_hero);
        cover.setScaleType(ImageView.ScaleType.CENTER_CROP);
        hero.addView(cover, match());
        View shade = new View(this);
        shade.setBackground(new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM,
                new int[]{0x66000000, 0x00000000, 0xB30A0B0D, BG}));
        hero.addView(shade, match());

        LinearLayout heroText = new LinearLayout(this);
        heroText.setOrientation(LinearLayout.VERTICAL);
        heroText.setGravity(Gravity.BOTTOM);
        heroText.setPadding(dp(20), 0, dp(20), land ? dp(16) : dp(6));
        TextView kicker = text(L.t("RECOMPILAÇÃO ESTÁTICA · ARM64"), 11, RED, true);
        kicker.setLetterSpacing(0.12f);
        heroText.addView(kicker);
        TextView title = text("RESIDENT EVIL 5", land ? 30 : 34, TEXT, true);
        title.setTypeface(Typeface.create("sans-serif-condensed", Typeface.BOLD));
        title.setLetterSpacing(0.02f);
        heroText.addView(title);
        statusChip = text("", 11, TEXT, true);
        statusChip.setPadding(dp(12), dp(5), dp(12), dp(5));
        LinearLayout.LayoutParams chipLp = wrap();
        chipLp.topMargin = dp(8);
        heroText.addView(statusChip, chipLp);
        // Resumo das escolhas atuais (renderizador, controles, rede): o que muda é no menu da engrenagem.
        summaryView = text("", 12, TEXT_DIM, false);
        summaryView.setPadding(0, dp(8), 0, 0);
        heroText.addView(summaryView);
        if (land) {
            LinearLayout.LayoutParams plp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(56));
            plp.topMargin = dp(16);
            heroText.addView(playButton, plp);
        }
        hero.addView(heroText, match());

        // Engrenagem = menu com todas as configurações; ao lado, idioma.
        hero.addView(settingsButton(), settingsLp(land ? 20 : 38));

        LinearLayout body = new LinearLayout(this);
        body.setOrientation(LinearLayout.VERTICAL);
        body.setPadding(dp(16), dp(10), dp(16), dp(16));

        // Progresso (mover/extrair/apagar)
        LinearLayout prog = card(body);
        progressCard = prog;
        progressTitle = text("", 14, TEXT, true);
        prog.addView(progressTitle);
        progressPercent = text("", 30, TEXT, true);
        progressPercent.setPadding(0, dp(6), 0, 0);
        prog.addView(progressPercent);
        progressBar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        progressBar.setMax(1000);
        progressBar.setProgressTintList(android.content.res.ColorStateList.valueOf(RED));
        progressBar.setProgressBackgroundTintList(android.content.res.ColorStateList.valueOf(0xFF3A3E46));   // trilho: antes cinza do tema, igual a "parada"
        progressBar.setIndeterminateTintList(android.content.res.ColorStateList.valueOf(RED));
        LinearLayout.LayoutParams pbLp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(8));
        pbLp.setMargins(0, dp(10), 0, dp(8));
        prog.addView(progressBar, pbLp);
        progressDetail = text("", 12, TEXT_DIM, false);
        progressDetail.setMaxLines(4);
        prog.addView(progressDetail);
        progressCancel = button(L.t("Cancelar"), SURFACE_2, TEXT, v -> {
            BuildService.cancel();
            progressCancel.setText(L.t("Cancelando…"));
        });
        progressCancel.setVisibility(View.GONE);
        prog.addView(progressCancel, buttonLp());
        prog.setVisibility(View.GONE);

        // Mover de /sdcard/re5
        LinearLayout mig = card(body);
        migrateCard = mig;
        mig.addView(cardTitle(L.t("Mover arquivos para a pasta do app"), AMBER));
        migrateText = text("", 13, TEXT_DIM, false);
        mig.addView(migrateText);
        mig.addView(button(L.t("Mover agora"), RED, TEXT, v -> migrateLegacy()), buttonLp());

        // Permissão
        LinearLayout perm = card(body);
        permCard = perm;
        perm.addView(cardTitle(L.t("Acesso aos arquivos"), AMBER));
        perm.addView(text(L.t("Permita o acesso para o app achar o game.rar em Download ou uma instalação antiga em /sdcard/re5. ")
                + L.t("Ele também é preciso para extrair o jogo e usar a pasta dos saves."), 13, TEXT_DIM, false));
        perm.addView(button(L.t("Permitir acesso"), SURFACE_2, TEXT, v -> requestStorageAccess()), buttonLp());

        // Instalar
        LinearLayout inst = card(body);
        installCard = inst;
        inst.addView(cardTitle("1. " + L.t("Arquivos do jogo"), TEXT));
        inst.addView(text(L.t("Escolha o .zip, .rar ou .7z com a pasta do jogo (nativePC_MT). Ele é extraído direto para a pasta do app, sem ser copiado antes."), 13, TEXT_DIM, false));
        inst.addView(text(L.t("Além dele, você vai precisar do executável limpo (re5dx9.clean.exe), pedido na etapa 2."), 13, AMBER, false));
        installRarButton = button("", RED, TEXT, v -> startExtraction(null, GameStorage.downloadedRar(this).getAbsolutePath()));
        inst.addView(installRarButton, buttonLp());
        inst.addView(button(L.t("Escolher arquivo…"), SURFACE_2, TEXT, v -> openArchivePicker()), buttonLp());

        // Código do jogo (gerado no PC a partir do executável do jogador)
        LinearLayout code = card(body);
        codeCard = code;
        code.addView(cardTitle("2. " + L.t("Executável limpo (re5dx9.clean.exe)"), TEXT));
        boolean canBuild = BuilderTools.available(this);
        code.addView(text(canBuild
                ? L.t("O port não traz o jogo: ele roda a decompilação do executável limpo (re5dx9.clean.exe) da sua cópia, compilada para o celular. Decompile aqui no celular ou escolha o .zip gerado no PC pelo RE5Builder. Os arquivos do jogo e os mods continuam sendo importados como antes.")
                : L.t("O port não traz o jogo: ele roda a decompilação do executável limpo (re5dx9.clean.exe) da sua cópia, compilada para o celular. Ela é feita no PC, com o RE5Builder. Escolha o .zip que ele ")
                        + L.t("gerou: o app o extrai na pasta do jogo. O jogo e os mods continuam sendo importados como antes."),
                13, TEXT_DIM, false));
        code.addView(text(L.t("Só os arquivos do jogo não bastam: sem este executável não dá para compilar nem jogar. Ele vem da sua cópia; o app não o fornece."), 13, AMBER, false));
        code.addView(text(L.t("Toda versão nova do app precisa compilar o jogo de novo: é no código compilado que ficam as correções. Muita gente usou o código da versão antiga no app novo, e os erros já corrigidos continuaram."), 13, TEXT_DIM, false));
        codeState = text("", 13, AMBER, false);
        code.addView(codeState);
        if (canBuild) code.addView(button(L.t("Decompilar aqui no celular…"), RED, TEXT, v -> confirmBuild()), buttonLp());
        code.addView(button(L.t("Escolher o zip do jogo decompilado…"), SURFACE_2, TEXT, v -> openCodePicker()), buttonLp());

        // Pasta dos saves
        LinearLayout sv = card(body);
        savesCard = sv;
        sv.addView(cardTitle("3. " + L.t("Pasta dos saves"), TEXT));
        sv.addView(text(L.t("Escolha uma pasta sua. Se já houver um save nela, o jogo começa por ele; os novos são gravados nela e não somem ao desinstalar."), 13, TEXT_DIM, false));
        sv.addView(button(L.t("Escolher a pasta dos saves…"), RED, TEXT, v -> pickFolder(REQUEST_SAVE_FOLDER)), buttonLp());

        // Arquivos do jogo
        LinearLayout info = card(body);
        info.addView(cardTitle(L.t("Arquivos do jogo"), TEXT));
        rowState = infoRow(info, L.t("Situação"));
        rowSize = infoRow(info, L.t("Tamanho"));
        rowWhere = infoRow(info, L.t("Local"));
        rowSaves = infoRow(info, L.t("Saves"));
        moveToAppButton = button(L.t("Mover o jogo para a pasta do app…"), SURFACE_2, TEXT, v -> confirmMoveToApp());
        info.addView(moveToAppButton, buttonLp());
        info.addView(button(L.t("Escolher a pasta dos saves…"), SURFACE_2, TEXT, v -> pickFolder(REQUEST_SAVE_FOLDER)), buttonLp());
        LinearLayout actions = new LinearLayout(this);
        actions.setOrientation(LinearLayout.HORIZONTAL);
        actions.addView(button(L.t("Ver arquivos"), SURFACE_2, TEXT, v -> browse(GameStorage.gameDir(this))), weightLp());
        actions.addView(button(L.t("Apagar"), SURFACE_2, 0xFFFF8A8A, v -> confirmDeleteGame()), weightLp());
        filesActions = actions;
        LinearLayout.LayoutParams aLp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(46));
        aLp.topMargin = dp(12);
        info.addView(actions, aLp);

        // game.rar sobrando
        LinearLayout clean = card(body);
        rarCleanCard = clean;
        clean.addView(cardTitle(L.t("Liberar espaço"), TEXT));
        rarCleanText = text("", 13, TEXT_DIM, false);
        clean.addView(rarCleanText);
        clean.addView(button(L.t("Apagar game.rar"), SURFACE_2, 0xFFFF8A8A, v -> confirmDeleteRar()), buttonLp());

        // Conquistas: troféu, contagem e o botão da lista.
        LinearLayout ach = card(body);
        LinearLayout achHead = new LinearLayout(this);
        achHead.setOrientation(LinearLayout.HORIZONTAL);
        achHead.setGravity(Gravity.CENTER_VERTICAL);
        ImageView trophy = new ImageView(this);
        trophy.setImageResource(R.drawable.ic_trophy);
        achHead.addView(trophy, new LinearLayout.LayoutParams(dp(36), dp(36)));
        LinearLayout achText = new LinearLayout(this);
        achText.setOrientation(LinearLayout.VERTICAL);
        achText.setPadding(dp(12), 0, 0, 0);
        TextView achTitle = text(L.t("Conquistas"), 15, TEXT, true);
        achText.addView(achTitle);
        achievementsCount = text("", 13, TEXT_DIM, false);
        achText.addView(achievementsCount);
        achHead.addView(achText, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        ach.addView(achHead);
        ach.addView(button(L.t("Ver conquistas"), SURFACE_2, TEXT, v -> startActivity(new Intent(this, AchievementsActivity.class))), buttonLp());

        // Aparelho
        LinearLayout dev = card(body);
        dev.addView(cardTitle(L.t("Aparelho"), TEXT));
        rowDevice = text("", 13, TEXT_DIM, false);
        dev.addView(rowDevice);

        // Agradecimentos e créditos
        LinearLayout thanks = card(body);
        thanks.addView(cardTitle(L.t("Agradecimentos"), TEXT));
        thanks.addView(text(L.t("Obrigado a quem fez a tradução e a dublagem em português e aos projetos abertos que ")
                + L.t("tornam este app possível."), 13, TEXT_DIM, false));
        thanks.addView(button(L.t("Ver créditos"), SURFACE_2, TEXT, v -> showCredits()), buttonLp());

        if (land) {
            // Horizontal: capa e JOGAR à esquerda, cartões rolando à direita.
            LinearLayout row = new LinearLayout(this);
            row.setOrientation(LinearLayout.HORIZONTAL);
            row.addView(hero, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 0.44f));
            ScrollView scroll = new ScrollView(this);
            scroll.setFillViewport(true);
            scroll.addView(body);
            row.addView(scroll, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 0.56f));
            root.addView(row, match());
            root.setOnApplyWindowInsetsListener((v, insets) -> {
                android.graphics.Insets b = insets.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
                heroText.setPadding(dp(20) + b.left, 0, dp(20), dp(16) + b.bottom);
                body.setPadding(dp(16), dp(12) + b.top, dp(16) + b.right, dp(16) + b.bottom);
                return insets;
            });
        } else {
            ScrollView scroll = new ScrollView(this);
            scroll.setFillViewport(true);
            LinearLayout col = new LinearLayout(this);
            col.setOrientation(LinearLayout.VERTICAL);
            scroll.addView(col);
            col.addView(hero, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(340)));
            col.addView(body);
            root.addView(scroll, match());

            // Botão de jogar fixo embaixo
            LinearLayout bottom = new LinearLayout(this);
            bottom.setOrientation(LinearLayout.VERTICAL);
            bottom.setBackground(new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM, new int[]{0x000A0B0D, BG, BG}));
            bottom.setPadding(dp(16), dp(22), dp(16), dp(16));
            bottom.addView(playButton, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(58)));
            FrameLayout.LayoutParams bLp = new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.BOTTOM);
            root.addView(bottom, bLp);

            // Borda a borda: a capa passa por baixo da barra de status; o resto respeita as barras.
            root.setOnApplyWindowInsetsListener((v, insets) -> {
                int bottomInset = insets.getInsets(WindowInsets.Type.systemBars()).bottom;
                bottom.setPadding(dp(16), dp(22), dp(16), dp(16) + bottomInset);
                body.setPadding(dp(16), dp(10), dp(16), dp(110) + bottomInset);
                return insets;
            });
        }
        return root;
    }

    /** Botão redondo da capa (engrenagem, idioma). */
    private TextView roundButton(String glyph, int sp, View.OnClickListener l) {
        TextView b = new TextView(this);
        b.setText(glyph);
        b.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp);
        b.setGravity(Gravity.CENTER);
        b.setTextColor(TEXT);
        GradientDrawable bg = new GradientDrawable();
        bg.setShape(GradientDrawable.OVAL);
        bg.setColor(0xAA15171B);
        bg.setStroke(dp(1), 0x66FFFFFF);
        b.setBackground(bg);
        b.setOnClickListener(l);
        return b;
    }

    /** Botão "CONFIGURAÇÕES" da capa: um rótulo claro em vez de um ícone solto. */
    private TextView settingsButton() {
        TextView b = text(L.t("CONFIGURAÇÕES"), 12, Color.WHITE, true);
        b.setLetterSpacing(0.1f);
        b.setGravity(Gravity.CENTER);
        b.setPadding(dp(16), dp(10), dp(16), dp(10));
        GradientDrawable bg = new GradientDrawable();
        bg.setColor(0xCC15171B);
        bg.setCornerRadius(dp(22));
        bg.setStroke(dp(1), RED);
        b.setBackground(bg);
        b.setClickable(true);
        b.setOnClickListener(v -> openSettings(SettingsActivity.TAB_MENU));
        return b;
    }

    private FrameLayout.LayoutParams settingsLp(int topDp) {
        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.TOP | Gravity.END);
        lp.setMargins(0, dp(topDp), dp(18), 0);
        return lp;
    }

    private FrameLayout.LayoutParams roundLp(int topDp, int endDp) {
        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(dp(44), dp(44), Gravity.TOP | Gravity.END);
        lp.setMargins(0, dp(topDp), dp(endDp), 0);
        return lp;
    }

    /** Linha da capa com o que está ligado: renderizador, controles na tela e multiplayer. */
    private void updateSummary() {
        if (summaryView == null) return;
        android.content.SharedPreferences p = getSharedPreferences(ControlsOptions.PREFS, MODE_PRIVATE);
        boolean vk2 = !"dxvk".equals(p.getString("gfx_renderer", ""));
        String tm = p.getString("touch_mode", "");
        String ctl = "off".equals(tm) ? L.t("sem controles na tela") : L.t("controles na tela");
        boolean lan = p.getBoolean("lan_enabled", true);
        String net = !lan ? L.t("LAN desligada") : "LAN" + (p.getBoolean("lan_bluetooth", true) ? " + Bluetooth" : "");
        summaryView.setText((vk2 ? "Vulkan 1.1" : "DXVK") + " · " + ctl + " · " + net);
    }

    private static final int SURFACE_2 = 0xFF22252B;

    private LinearLayout card(LinearLayout parent) {
        LinearLayout c = new LinearLayout(this);
        c.setOrientation(LinearLayout.VERTICAL);
        c.setPadding(dp(16), dp(14), dp(16), dp(16));
        GradientDrawable bg = new GradientDrawable();
        bg.setColor(SURFACE);
        bg.setCornerRadius(dp(16));
        bg.setStroke(dp(1), STROKE);
        c.setBackground(bg);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.topMargin = dp(12);
        parent.addView(c, lp);
        return c;
    }

    private TextView cardTitle(String s, int color) {
        TextView t = text(s, 15, color, true);
        t.setPadding(0, 0, 0, dp(6));
        return t;
    }

    private TextView infoRow(LinearLayout parent, String label) {
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setPadding(0, dp(5), 0, dp(5));
        TextView l = text(label, 13, TEXT_DIM, false);
        row.addView(l, new LinearLayout.LayoutParams(dp(92), ViewGroup.LayoutParams.WRAP_CONTENT));
        TextView v = text("", 13, TEXT, false);
        row.addView(v, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        parent.addView(row);
        return v;
    }

    private TextView text(String s, int sp, int color, boolean bold) {
        TextView t = new TextView(this);
        t.setText(s);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp);
        t.setTextColor(color);
        t.setTypeface(Typeface.create(bold ? "sans-serif-medium" : "sans-serif", bold ? Typeface.BOLD : Typeface.NORMAL));
        t.setLineSpacing(0, 1.15f);
        return t;
    }

    private TextView button(String s, int bg, int fg, View.OnClickListener l) {
        TextView b = text(s, 14, fg, true);
        b.setGravity(Gravity.CENTER);
        b.setAllCaps(false);
        GradientDrawable d = new GradientDrawable();
        d.setColor(bg);
        d.setCornerRadius(dp(12));
        b.setBackground(d);
        b.setClickable(true);
        b.setFocusable(true);
        b.setForeground(getDrawable(android.R.drawable.list_selector_background));
        b.setOnClickListener(l);
        return b;
    }

    private LinearLayout.LayoutParams buttonLp() {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(46));
        lp.topMargin = dp(12);
        return lp;
    }

    private LinearLayout.LayoutParams weightLp() {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1f);
        lp.setMargins(dp(4), 0, dp(4), 0);
        return lp;
    }

    private GradientDrawable flat(int color, int radiusDp) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(color);
        d.setCornerRadius(dp(radiusDp));
        return d;
    }

    private GradientDrawable pill(int bg, int stroke) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(bg);
        d.setCornerRadius(dp(20));
        d.setStroke(dp(1), stroke);
        return d;
    }

    private static FrameLayout.LayoutParams match() {
        return new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT);
    }

    private static LinearLayout.LayoutParams wrap() {
        return new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
    }

    private int dp(int v) {
        return (int) TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v, getResources().getDisplayMetrics());
    }

    private static class LanConfig {
        String name = L.t("Jogador");
        String country = "BR";
        String hosts = "";
        String server = "";      // servidor= : IP:PORTA do re5_server (retransmissão); vazio = só a rede local
        String bluetooth = "";   // bluetooth= : "host" ou nome/MAC do aparelho pareado; vazio = desligado
        String maq = "";         // maq= : chave do aparelho que gravou o arquivo (o runtime a confere); preservada
        long id = 0;
    }

    private File lanConfigFile() {
        return new File(GameStorage.gameDir(this), "user/drive_c/Users/Player/re5_lan.ini");
    }

    private LanConfig loadLanConfig() {
        LanConfig cfg = new LanConfig();
        File f = lanConfigFile();
        if (f.isFile()) {
            try (BufferedReader r = new BufferedReader(new FileReader(f))) {
                String line;
                while ((line = r.readLine()) != null) {
                    line = line.trim();
                    if (line.startsWith("#") || line.startsWith(";") || !line.contains("=")) continue;
                    int eq = line.indexOf('=');
                    String key = line.substring(0, eq).trim();
                    String val = line.substring(eq + 1).trim();
                    if (key.equalsIgnoreCase("nome") || key.equalsIgnoreCase("name")) cfg.name = val;
                    else if (key.equalsIgnoreCase("pais") || key.equalsIgnoreCase("country")) cfg.country = val;
                    else if (key.equalsIgnoreCase("hosts")) cfg.hosts = val;
                    else if (key.equalsIgnoreCase("servidor") || key.equalsIgnoreCase("server")) cfg.server = val;
                    else if (key.equalsIgnoreCase("bluetooth")) cfg.bluetooth = val;
                    else if (key.equalsIgnoreCase("maq")) cfg.maq = val;
                    else if (key.equalsIgnoreCase("id")) {
                        try { cfg.id = Long.parseLong(val); } catch (NumberFormatException ignored) {}
                    }
                }
            } catch (Exception ignored) {}
        }
        return cfg;
    }

    /* Mesmo formato que o runtime grava (steam_lan.c, write_identity): ele relê no início do jogo. */
    private void saveLanConfig(String name, String country, String hosts, String server, String bluetooth, String maq, long existingId) {
        File f = lanConfigFile();
        File parent = f.getParentFile();
        if (parent != null && !parent.exists()) parent.mkdirs();

        long id = existingId >= 100000 && existingId < 1000000 ? existingId : (100000 + (long) (Math.random() * 900000));
        name = name != null ? name.replace("#", "").trim() : "";
        if (name.isEmpty()) name = L.t("Jogador");
        if (name.length() > LAN_NAME_MAX) name = name.substring(0, LAN_NAME_MAX);
        country = country != null && country.trim().length() >= 2 ? country.trim().substring(0, 2).toUpperCase(Locale.US) : "BR";
        hosts = hosts != null ? hosts.replace(" ", "").replace(";", ",").trim() : "";
        server = server != null ? server.replace(" ", "").trim() : "";
        bluetooth = bluetooth != null ? bluetooth.replace("\n", " ").replace("\r", " ").trim() : "";
        maq = maq != null ? maq.trim() : "";

        try (FileWriter w = new FileWriter(f)) {
            w.write("# Identidade do jogador no multiplayer LAN do RE5.\n"
                    + "# Tambem editavel no launcher do app (Multiplayer).\n"
                    + "# nome:  o que os outros jogadores veem (ate " + LAN_NAME_MAX + " caracteres, sem '#').\n"
                    + "# pais:  codigo de duas letras da bandeira (BR, PT, US...).\n"
                    + "# bluetooth: \"host\" (espera o outro) ou o nome/MAC do aparelho pareado (conecta); vazio = desligado.\n"
                    + "# servidor: IP:PORTA de um re5_server (retransmissao; vazio = so a rede local).\n"
                    + "# hosts: IPs de hosts para procurar direto, separados por virgula (rede sem broadcast).\n"
                    + "# id:    seu codigo unico na rede; nao copie este arquivo para outro aparelho.\n"
                    + "#        Apague a linha para gerar um novo.\n");
            w.write("nome=" + name + "\n");
            w.write("pais=" + country + "\n");
            w.write("hosts=" + hosts + "\n");
            w.write("servidor=" + server + "\n");
            w.write("bluetooth=" + bluetooth + "\n");
            w.write("id=" + id + "\n");
            if (!maq.isEmpty()) w.write("maq=" + maq + "\n");   // o runtime só troca o ID se esta chave for de outro aparelho
        } catch (Exception e) {
            Toast.makeText(this, L.t("Erro ao salvar re5_lan.ini: ") + e.getMessage(), Toast.LENGTH_SHORT).show();
        }
    }

    private static final int LAN_NAME_MAX = 24;   // RE5_LAN_MAX_NAME_LEN

    private void refreshLan() {
        updateSummary();
    }

    /** IPv4 das interfaces ativas (Wi-Fi, hotspot): o parceiro digita um destes em "Procurar em". */
    private static String localIpv4() {
        StringBuilder sb = new StringBuilder();
        try {
            for (java.net.NetworkInterface ni : java.util.Collections.list(java.net.NetworkInterface.getNetworkInterfaces())) {
                if (!ni.isUp() || ni.isLoopback()) continue;
                String n = ni.getName();
                if (n.startsWith("rmnet") || n.startsWith("ccmni") || n.startsWith("dummy")) continue;   // dados móveis
                for (java.net.InetAddress a : java.util.Collections.list(ni.getInetAddresses())) {
                    if (a instanceof java.net.Inet4Address && !a.isLoopbackAddress()) {
                        if (sb.length() > 0) sb.append(", ");
                        sb.append(a.getHostAddress());
                    }
                }
            }
        } catch (Exception ignored) {}
        return sb.toString();
    }

    /** servidor=: IP ou nome, com porta opcional (padrão 27040). */
    private static boolean validServer(String server) {
        return server.isEmpty() || server.matches("[A-Za-z0-9._-]+(:[0-9]{1,5})?");
    }

    private static boolean validHosts(String hosts) {
        if (hosts.isEmpty()) return true;
        for (String h : hosts.split(",")) {
            if (!h.matches("\\d{1,3}(\\.\\d{1,3}){3}")) return false;
            for (String p : h.split("\\.")) if (Integer.parseInt(p) > 255) return false;
        }
        return true;
    }

    private void showLanDialog() {
        LanConfig lan = loadLanConfig();
        ScrollView scroll = new ScrollView(this);
        LinearLayout col = new LinearLayout(this);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setPadding(dp(20), dp(16), dp(20), dp(16));
        scroll.addView(col);

        col.addView(text(L.t("Sua identidade no cooperativo em rede local. Vale na próxima vez que o jogo abrir."), 12, TEXT_DIM, false));

        col.addView(dialogFieldLabel(L.t("Nome do jogador (até ") + LAN_NAME_MAX + L.t(" letras)")));
        EditText editName = dialogEditText(lan.name);
        editName.setFilters(new android.text.InputFilter[]{new android.text.InputFilter.LengthFilter(LAN_NAME_MAX)});
        col.addView(editName);

        col.addView(dialogFieldLabel(L.t("País da bandeira (duas letras: BR, PT, US...)")));
        EditText editCountry = dialogEditText(lan.country);
        editCountry.setFilters(new android.text.InputFilter[]{new android.text.InputFilter.LengthFilter(2),
                new android.text.InputFilter.AllCaps()});
        col.addView(editCountry);

        col.addView(dialogFieldLabel(L.t("Procurar sessão nestes IPs (opcional)")));
        EditText editHosts = dialogEditText(lan.hosts);
        editHosts.setHint(L.t("Ex.: 192.168.1.100, 192.168.43.1"));
        col.addView(editHosts);
        String ips = localIpv4();
        col.addView(text(L.t("Deixe vazio para achar a sessão sozinho na rede. Use só se a rede bloqueia a busca: ")
                + L.t("o IP do aparelho que cria a sessão. O deste aparelho: ") + (ips.isEmpty() ? L.t("sem rede") : ips) + ".",
                12, TEXT_DIM, false));

        col.addView(dialogFieldLabel(L.t("Servidor de retransmissão (opcional)")));
        EditText editServer = dialogEditText(lan.server);
        editServer.setHint(L.t("Ex.: 203.0.113.5:27040"));
        col.addView(editServer);
        col.addView(text(L.t("Para redes diferentes ou Wi-Fi que isola os aparelhos. Rode o servidor_re5.bat num PC; ")
                + L.t("a porta padrão é 27040 (UDP)."), 12, TEXT_DIM, false));

        col.addView(dialogFieldLabel(L.t("Bluetooth (opcional)")));
        EditText editBt = dialogEditText(lan.bluetooth);
        editBt.setHint(L.t("host, ou o nome do aparelho pareado"));
        col.addView(editBt);
        col.addView(text(L.t("Sem Wi-Fi nem internet. Pareie os aparelhos antes, nas configurações do Android. ")
                + L.t("No que cria a sessão escreva host; no outro, o nome do aparelho pareado."), 12, TEXT_DIM, false));

        AlertDialog dlg = new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle(L.t("Multiplayer (LAN)"))
                .setView(scroll)
                .setPositiveButton(L.t("Salvar"), null)
                .setNegativeButton(L.t("Cancelar"), null)
                .create();
        dlg.setOnShowListener(d -> dlg.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v -> {
            String hosts = editHosts.getText().toString().replace(" ", "").replace(";", ",");
            if (!validHosts(hosts)) {
                editHosts.setError(L.t("IPs no formato 192.168.0.10, separados por vírgula"));
                return;
            }
            String server = editServer.getText().toString().replace(" ", "");
            if (!validServer(server)) {
                editServer.setError(L.t("Formato: IP ou nome, com porta opcional (192.168.0.10:27040)"));
                return;
            }
            saveLanConfig(editName.getText().toString(), editCountry.getText().toString(), hosts, server,
                    editBt.getText().toString(), lan.maq, lan.id);
            refreshLan();
            Toast.makeText(this, L.t("Multiplayer salvo"), Toast.LENGTH_SHORT).show();
            dlg.dismiss();
        }));
        dlg.show();
    }

    /** Créditos: o pacote de tradução e dublagem em português e os projetos abertos usados pelo app. */
    private static final String GITHUB = "https://github.com/PedroCavalcanti-coder/RE5-SteamVersion-RecompAndroid";

    private void showCredits() {
        String msg = L.t("Projeto") + "\n" + GITHUB + "\n\n"
                + L.t("Projetos abertos") + "\n"
                + "DXVK, SDL2, FAudio, FFmpeg, Dear ImGui, sse2neon, libadrenotools.\n\n"
                + L.t("Resident Evil 5 é obra e marca da Capcom. Este app é um projeto de fãs, sem ligação com a Capcom, e não ")
                + L.t("traz arquivos do jogo.");
        new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle(L.t("Créditos"))
                .setMessage(msg)
                .setPositiveButton(L.t("Abrir o GitHub"), (d, w) -> {
                    try { startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(GITHUB))); }
                    catch (RuntimeException e) { Toast.makeText(this, GITHUB, Toast.LENGTH_LONG).show(); }
                })
                .setNegativeButton("OK", null)
                .setNeutralButton(L.t("Licenças"), (d, w) -> showLicenses())
                .show();
    }

    /** Avisos e textos das licenças dos componentes de terceiros (assets/THIRD_PARTY_NOTICES.txt, gerado por scripts/gen_notices.py). */
    private void showLicenses() {
        String text;
        try (java.io.InputStream in = getAssets().open("THIRD_PARTY_NOTICES.txt")) {
            java.io.ByteArrayOutputStream bo = new java.io.ByteArrayOutputStream();
            byte[] buf = new byte[8192];
            int r;
            while ((r = in.read(buf)) != -1) bo.write(buf, 0, r);
            text = bo.toString("UTF-8");
        } catch (java.io.IOException e) {
            text = L.t("Não foi possível abrir os avisos de licença.");
        }
        TextView tv = new TextView(this);
        tv.setText(text);
        tv.setTextSize(11);
        tv.setTextIsSelectable(true);
        tv.setPadding(dp(16), dp(8), dp(16), dp(8));
        android.widget.ScrollView sv = new android.widget.ScrollView(this);
        sv.addView(tv);
        new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle(L.t("Licenças"))
                .setView(sv)
                .setPositiveButton("OK", null)
                .show();
    }

    private static final int REQUEST_SETTINGS = 1003;

    /** Escolha de idioma; a tela é refeita no idioma novo. */
    private void chooseLanguage() {
        String[] names = new String[L.NAMES.length];
        for (int i = 0; i < names.length; i++) names[i] = i < 2 ? L.t(L.NAMES[i]) : L.NAMES[i];
        new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle(L.t("Idioma"))
                .setSingleChoiceItems(names, L.savedIndex(this), (d, w) -> {
                    L.save(this, w);
                    d.dismiss();
                    recreate();
                }).show();
    }

    private void openSettings(int tab) {
        startActivityForResult(SettingsActivity.open(this, tab), REQUEST_SETTINGS);
    }

    /** Atalho da grade: ícone grande e nome. */
    private View tile(String icon, String label, Runnable r) {
        LinearLayout t = new LinearLayout(this);
        t.setOrientation(LinearLayout.VERTICAL);
        t.setGravity(Gravity.CENTER);
        t.setBackground(flat(SURFACE_2, 14));
        t.setClickable(true);
        t.setForeground(getDrawable(android.R.drawable.list_selector_background));
        TextView i = text(icon, 24, TEXT, false);
        i.setGravity(Gravity.CENTER);
        t.addView(i);
        TextView l = text(label, 12, TEXT, true);
        l.setGravity(Gravity.CENTER);
        l.setPadding(0, dp(4), 0, 0);
        t.addView(l);
        t.setOnClickListener(v -> r.run());
        return t;
    }

    private TextView dialogFieldLabel(String label) {
        TextView t = text(label, 12, TEXT_DIM, false);
        t.setPadding(0, dp(10), 0, dp(4));
        return t;
    }

    private EditText dialogEditText(String value) {
        EditText e = new EditText(this);
        e.setText(value != null ? value : "");
        e.setTextColor(TEXT);
        e.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        e.setPadding(dp(12), dp(10), dp(12), dp(10));
        GradientDrawable bg = new GradientDrawable();
        bg.setColor(SURFACE_2);
        bg.setCornerRadius(dp(8));
        bg.setStroke(dp(1), STROKE);
        e.setBackground(bg);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.bottomMargin = dp(4);
        e.setLayoutParams(lp);
        return e;
    }

    private View dialogDivider() {
        View v = new View(this);
        v.setBackgroundColor(STROKE);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(1));
        lp.setMargins(0, dp(16), 0, dp(14));
        v.setLayoutParams(lp);
        return v;
    }
}
