package com.re5.recompiled;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.SeekBar;
import android.widget.Switch;
import android.widget.TextView;
import android.widget.Toast;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileReader;
import java.io.FileWriter;
import java.io.IOException;
import java.util.List;
import java.util.Locale;

/**
 * Configurações em tela cheia, no estilo dos emuladores: abas no alto (Gráficos, Controles, HUD,
 * Desempenho, Rede, Avançado) e uma lista de opções com título, descrição e controle.
 *
 * Onde cada opção vai:
 * - prefs "re5_settings": lidas pelo GameActivity (variáveis do runtime, toque, HUD);
 * - config.ini do jogo (GameConfigIni): resolução, qualidade, sombras, JobThread;
 * - re5_env.txt na pasta do jogo: variáveis RE5_* livres (Avançado).
 */
public final class SettingsActivity extends Activity {

    public static final String EXTRA_TAB = "tab";

    static final int TAB_GRAPHICS = 0, TAB_CONTROLS = 1, TAB_HUD = 2, TAB_PERF = 3, TAB_NET = 4, TAB_ADV = 5,
            TAB_MODS = 6, TAB_SAVES = 7, TAB_LANG = 8;
    /** Nome (em português; L.t na hora de mostrar) e ícone de cada aba, indexados pelo TAB_*. */
    private static final String[] TAB_NAME = {"Gráficos", "Controles", "HUD", "Processador", "Multiplayer", "Avançado", "Mods", "Saves", "Idioma"};
    /** Ordem no menu. */
    /** Página inicial do menu (só na vertical): a lista de todas as categorias. */
    static final int TAB_MENU = -1;
    private static final String[] TAB_DESC = {
            "Renderizador, resolução, qualidade e limite de FPS", "Tipo de controle na tela, opacidade, analógico e layout",
            "Monitor de desempenho na tela", "Modo paralelo e threads de trabalho", "LAN, Bluetooth, nome e bandeira",
            "Variáveis do runtime (re5_env.txt) e caches", "Ligar, desligar e ordenar mods", "Pasta externa, exportar, importar e apagar saves",
            "Idioma do app"};
    private static final int[] TAB_ORDER = {TAB_GRAPHICS, TAB_CONTROLS, TAB_MODS, TAB_PERF, TAB_HUD, TAB_SAVES, TAB_LANG, TAB_ADV};

    private static final int BG = 0xFF0A0B0D, SURFACE = 0xFF15171B, SURFACE_2 = 0xFF22252B, STROKE = 0xFF25282E;
    private static final int TEXT = 0xFFF1F1F1, TEXT_DIM = 0xFF9BA1A8, RED = 0xFFC8102E;

    private SharedPreferences prefs;
    private GameConfigIni ini;
    private LinearLayout tabBar, content;
    private boolean landscape, fromMenu;
    private int tab;
    private View tabScroller;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        L.init(this);
        getWindow().setStatusBarColor(BG);
        getWindow().setNavigationBarColor(BG);
        prefs = getSharedPreferences(ControlsOptions.PREFS, MODE_PRIVATE);
        ini = new GameConfigIni(GameStorage.gameDir(this));
        tab = getIntent().getIntExtra(EXTRA_TAB, TAB_MENU);
        fromMenu = tab == TAB_MENU;   // veio da engrenagem: na vertical, voltar leva ao menu
        buildUi();
    }

    @Override
    public void onConfigurationChanged(android.content.res.Configuration cfg) {
        super.onConfigurationChanged(cfg);
        buildUi();   // girou a tela: refaz o layout (lista à esquerda na horizontal, abas no alto na vertical)
    }

    /** Horizontal: lista de categorias à esquerda e opções à direita (como nos emuladores). Vertical: abas no alto. */
    private void buildUi() {
        landscape = getResources().getConfiguration().orientation == android.content.res.Configuration.ORIENTATION_LANDSCAPE;
        tabScroller = null;

        content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        ScrollView scroll = new ScrollView(this);
        scroll.addView(content);

        LinearLayout root = new LinearLayout(this);
        root.setBackgroundColor(BG);
        if (landscape) {
            content.setPadding(dp(20), dp(8), dp(28), dp(32));
            root.setOrientation(LinearLayout.HORIZONTAL);
            LinearLayout side = new LinearLayout(this);
            side.setOrientation(LinearLayout.VERTICAL);
            side.setBackgroundColor(SURFACE);
            LinearLayout header = new LinearLayout(this);
            header.setGravity(Gravity.CENTER_VERTICAL);
            header.setPadding(dp(8), dp(12), dp(12), dp(8));
            TextView back = text("←", 24, TEXT, true);
            back.setPadding(dp(12), dp(4), dp(12), dp(4));
            back.setOnClickListener(v -> onBackPressed());
            header.addView(back);
            header.addView(text(L.t("Configurações"), 19, TEXT, true));
            side.addView(header);
            tabBar = new LinearLayout(this);
            tabBar.setOrientation(LinearLayout.VERTICAL);
            tabBar.setPadding(dp(10), dp(4), dp(10), dp(16));
            ScrollView nav = new ScrollView(this);
            nav.setVerticalScrollBarEnabled(false);
            nav.addView(tabBar);
            side.addView(nav, new LinearLayout.LayoutParams(-1, 0, 1f));
            root.addView(side, new LinearLayout.LayoutParams(dp(250), -1));
            root.addView(scroll, new LinearLayout.LayoutParams(0, -1, 1f));
        } else {
            content.setPadding(dp(16), dp(4), dp(16), dp(32));
            root.setOrientation(LinearLayout.VERTICAL);
            LinearLayout header = new LinearLayout(this);
            header.setOrientation(LinearLayout.HORIZONTAL);
            header.setGravity(Gravity.CENTER_VERTICAL);
            header.setPadding(dp(8), dp(10), dp(16), dp(6));
            TextView back = text("←", 24, TEXT, true);
            back.setPadding(dp(12), dp(4), dp(16), dp(4));
            back.setOnClickListener(v -> onBackPressed());
            header.addView(back);
            header.addView(text(L.t("Configurações"), 22, TEXT, true));
            root.addView(header);
            HorizontalScrollView hs = new HorizontalScrollView(this);
            hs.setHorizontalScrollBarEnabled(false);
            tabBar = new LinearLayout(this);
            tabBar.setOrientation(LinearLayout.HORIZONTAL);
            tabBar.setPadding(dp(12), dp(4), dp(12), dp(10));
            hs.addView(tabBar);
            tabScroller = hs;
            root.addView(hs);
            root.addView(scroll, new LinearLayout.LayoutParams(-1, 0, 1f));
        }

        root.setOnApplyWindowInsetsListener((v, insets) -> {
            if (Build.VERSION.SDK_INT >= 30) {
                android.graphics.Insets b = insets.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
                v.setPadding(b.left, b.top, b.right, b.bottom);
            }
            return insets;
        });
        setContentView(root);
        showTab(tab);
    }

    @Override
    public void onBackPressed() {
        if (!landscape && fromMenu && tab != TAB_MENU) showTab(TAB_MENU);
        else super.onBackPressed();
    }

    private void showTab(int t) {
        if (landscape && t == TAB_MENU) t = TAB_GRAPHICS;   // na horizontal a lista fica sempre à esquerda
        tab = t;
        if (tabScroller != null) tabScroller.setVisibility(View.GONE)   /* na vertical o menu já é a navegação */;
        tabBar.removeAllViews();
        for (int id : TAB_ORDER) {
            final int idx = id;
            boolean sel = id == t;
            TextView chip;
            LinearLayout.LayoutParams lp;
            GradientDrawable d = new GradientDrawable();
            if (landscape) {
                chip = text(L.t(TAB_NAME[id]), 15, sel ? Color.WHITE : TEXT_DIM, sel);
                chip.setPadding(dp(14), dp(12), dp(14), dp(12));
                d.setCornerRadius(dp(12));
                d.setColor(sel ? RED : 0x00000000);
                lp = new LinearLayout.LayoutParams(-1, -2);
                lp.bottomMargin = dp(4);
            } else {
                chip = text(L.t(TAB_NAME[id]), 14, sel ? Color.WHITE : TEXT_DIM, true);
                chip.setPadding(dp(16), dp(8), dp(16), dp(8));
                d.setCornerRadius(dp(20));
                d.setColor(sel ? RED : SURFACE);
                d.setStroke(dp(1), sel ? RED : STROKE);
                lp = new LinearLayout.LayoutParams(-2, -2);
                lp.rightMargin = dp(8);
            }
            chip.setBackground(d);
            chip.setOnClickListener(v -> showTab(idx));
            tabBar.addView(chip, lp);
        }
        content.removeAllViews();
        if (t == TAB_MENU) {
            buildMenu();
            return;
        }
        switch (t) {
            case TAB_GRAPHICS: buildGraphics(); break;
            case TAB_CONTROLS: buildControls(); break;
            case TAB_HUD: buildHud(); break;
            case TAB_PERF: buildPerf(); break;
            case TAB_MODS: buildMods(); break;
            case TAB_SAVES: buildSaves(); break;
            case TAB_LANG: buildLanguage(); break;
            default: buildAdvanced(); break;
        }
    }

    // ------------------------------------------------------------------ abas

    /** Menu da vertical: uma linha por categoria. */
    private void buildMenu() {
        section(L.t("Configurações"));
        for (int id : TAB_ORDER) {
            LinearLayout c = card(L.t(TAB_NAME[id]), L.t(TAB_DESC[id]));
            c.addView(text("›", 22, TEXT_DIM, false));
            final int idx = id;
            c.setOnClickListener(v -> showTab(idx));
        }
    }

    private void buildGraphics() {
        section(L.t("Renderização"));
        choicePref(L.t("Renderizador"), L.t("DXVK é o padrão e o mais testado. Vulkan 1.1 nativo (vk2) é experimental: pode ficar mais leve ou mais pesado, só medindo."),
                new String[]{L.t("DXVK (padrão)"), L.t("Vulkan 1.1 nativo (vk2, experimental)")}, new String[]{"", "vk2"}, "gfx_renderer");
        String res = ini.get("DISPLAY", "Resolution", "1280x720");
        String[] resVals = {"640x360", "854x480", "960x540", "1280x720", "1600x900", "1920x1080"};
        choiceIni(L.t("Resolução interna"), L.t("Resolução em que o jogo desenha; a tela estica para caber. Menor = mais FPS."),
                resVals, resVals, "DISPLAY", "Resolution", res);
        choicePref(L.t("Limite de FPS"), L.t("Segura o jogo num ritmo fixo: menos calor e bateria, quadro mais estável."),
                new String[]{L.t("Sem limite"), L.t("30 FPS"), L.t("45 FPS"), L.t("60 FPS")}, new String[]{"", "30", "45", "60"}, "gfx_fps_cap");
        choicePref(L.t("Sincronia vertical (Vulkan próprio)"), L.t("Com vsync a tela não rasga, mas o FPS segue a taxa da tela."),
                new String[]{L.t("Como o jogo pedir"), L.t("Ligada (FIFO)"), L.t("Desligada (mailbox)"), L.t("Desligada (imediato)")},
                new String[]{"", "fifo", "mailbox", "immediate"}, "gfx_present");
        choicePref(L.t("Quadros em voo (Vulkan próprio)"), L.t("Mais quadros = mais FPS e mais atraso de entrada."),
                new String[]{L.t("Padrão (3)"), L.t("1 (menor atraso)"), "2", "3"}, new String[]{"", "1", "2", "3"}, "gfx_latency");
        disabledRow(L.t("OpenGL ES 3.x (RE5_GFX=gl)"),
                L.t("Sem tradutor Direct3D 9 para GLES integrado. Para testar, informe RE5_D3D9_LIB em Avançado → re5_env.txt."));

        section(L.t("Qualidade do jogo (config.ini)"));
        if (!ini.exists()) note(L.t("O config.ini aparece depois que o jogo abrir uma vez; até lá vale o padrão do jogo."));
        String[] q3 = {L.t("Baixa"), L.t("Média"), L.t("Alta")};
        String[] q3v = {"LOW", "MIDDLE", "HIGH"};
        choiceIni(L.t("Sombras"), L.t("Mais caras na GPU."), q3, q3v, "GRAPHICS", "ShadowQuality", ini.get("GRAPHICS", "ShadowQuality", "LOW"));
        choiceIni(L.t("Texturas"), L.t("Mais memória."), q3, q3v, "GRAPHICS", "TextureDetail", ini.get("GRAPHICS", "TextureDetail", "LOW"));
        choiceIni(L.t("Efeitos"), L.t("Fumaça, fogo e partículas."), q3, q3v, "GRAPHICS", "EffectQuality", ini.get("GRAPHICS", "EffectQuality", "LOW"));
        choiceIni(L.t("Iluminação"), "", q3, q3v, "GRAPHICS", "Lighting", ini.get("GRAPHICS", "Lighting", "LOW"));
        choiceIni(L.t("Desfoque de movimento"), "", new String[]{L.t("Desligado"), L.t("Baixo"), L.t("Alto")}, new String[]{"NONE", "LOW", "HIGH"},
                "GRAPHICS", "MotionBlurQuality", ini.get("GRAPHICS", "MotionBlurQuality", "NONE"));
    }

    private void buildControls() {
        section(L.t("Controles na tela"));
        action(L.t("Editar layout"), L.t("Arraste os botões e pince para mudar o tamanho de cada um."),
                () -> startActivity(new Intent(this, ControlsEditorActivity.class)));
        switchPref(L.t("Mostrar os controles na tela"), "", "touch_enabled", true);
        sliderPref(L.t("Sensibilidade da câmera"), L.t("Arrastar no lado direito gira a câmera (e a mira)."), "touch_look_sens", 50, 400, 100f, 1f, "%");
        switchPref(L.t("Inverter o eixo vertical da câmera"), "", "touch_invert_y", false);
        sliderPref(L.t("Opacidade dos botões"), "", "touch_opacity", 20, 100, 100f, 0.85f, "%");
        sliderPref(L.t("Tamanho de todos os botões"), L.t("Cada botão também tem tamanho próprio no editor."), "touch_scale", 60, 160, 100f, 1f, "%");
        switchPref(L.t("Vibrar ao tocar nos botões"), "", "touch_vibration", true);
        switchPref(L.t("Menus por botões"), L.t("Desligado: toque direto no item do menu. Ligado: setas ou analógico + OK/Voltar."),
                "touch_menu_buttons", false);
        switchPref(L.t("Esconder com controle físico"), L.t("Os botões voltam no primeiro toque na tela."), "touch_hide_with_pad", true);
        buildVibration();
        section(L.t("Como os botões agem"));
        note(L.t("Correr, Mirar e Faca alternam: um toque liga, outro desliga. A arma atira mirando ou dá a facada com a faca ")
                + L.t("pronta; sem nenhum dos dois, segurar a arma mira e atira. Recarregar funciona mirando ou não. O ")
                + L.t("inventário abre com o toque ligado para escolher os itens; toque no ícone de novo para fechar."));
    }

    private void buildVibration() {
        section(L.t("Vibração"));
        switchPrefReload(L.t("Vibração"), L.t("O jogo vibra o controle em tiros, explosões e dano."), "vib_enabled", true);
        if (!prefs.getBoolean("vib_enabled", true)) return;
        switchPref(L.t("Vibrar o celular quando não houver controle"), L.t("Sem controle físico conectado, o celular vibra no lugar."), "vib_phone", false);
        sliderPref(L.t("Potência máxima da vibração"), L.t("Limita a força, no controle e no celular. 100% é o que o jogo pede."), "vib_power", 10, 100, 100f, 1f, "%");
        action(L.t("Testar vibração"), L.t("Vibra o controle conectado e o celular, na potência escolhida."), this::testVibration);
    }

    /** Vibra o celular e todo controle conectado que tenha motor, na potência escolhida. */
    private void testVibration() {
        float power = Math.max(0.1f, Math.min(1f, prefs.getFloat("vib_power", 1f)));
        int amp = Math.max(1, Math.round(255 * power));
        int pads = 0;
        try {
            for (int id : android.view.InputDevice.getDeviceIds()) {
                android.view.InputDevice d = android.view.InputDevice.getDevice(id);
                if (d == null || (d.getSources() & (android.view.InputDevice.SOURCE_GAMEPAD | android.view.InputDevice.SOURCE_JOYSTICK)) == 0) continue;
                android.os.Vibrator v = d.getVibrator();
                if (v != null && v.hasVibrator()) {
                    Rumble.play(v, amp, 700);
                    pads++;
                }
            }
        } catch (RuntimeException ignored) {}
        boolean phone = false;
        try {
            android.os.Vibrator v = (android.os.Vibrator) getSystemService(VIBRATOR_SERVICE);
            if (v != null && v.hasVibrator()) {
                Rumble.play(v, amp, 700);
                phone = true;
            }
        } catch (RuntimeException ignored) {}
        Toast.makeText(this, (phone ? L.t("Celular: vibrou") : L.t("Celular: sem vibração")) + " · "
                + (pads > 0 ? L.t("Controle: vibrou") : L.t("Controle: nenhum com vibração")), Toast.LENGTH_LONG).show();
    }

    private void buildHud() {
        section(L.t("Monitor de desempenho"));
        switchPref(L.t("Mostrar o monitor"), L.t("FPS e uso do aparelho por cima do jogo."), "hud_enabled", true);
        int pos = prefs.getInt("hud_pos", HudPrefs.POS_TOP_LEFT);
        row(L.t("Posição"), L.t(HudPrefs.POS_NAMES[pos]), v -> new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle(L.t("Posição"))
                .setSingleChoiceItems(trAll(HudPrefs.POS_NAMES), prefs.getInt("hud_pos", 0), (d, w) -> {
                    prefs.edit().putInt("hud_pos", w).apply();
                    d.dismiss();
                    showTab(TAB_HUD);
                }).show());
        section(L.t("O que mostrar"));
        int items = prefs.getInt("hud_items", HudPrefs.DEFAULT_ITEMS);
        hudItem(L.t("Quadros por segundo (FPS)"), HudPrefs.ITEM_FPS, items);
        hudItem(L.t("Tempo de quadro (ms)"), HudPrefs.ITEM_MS, items);
        hudItem(L.t("CPU do jogo (%)"), HudPrefs.ITEM_CPU, items);
        hudItem(L.t("GPU (% de uso e MHz)"), HudPrefs.ITEM_GPU, items);
        hudItem(L.t("Memória (RAM)"), HudPrefs.ITEM_RAM, items);
    }

    private void buildPerf() {
        section(L.t("Processador"));
        switchPref(L.t("Modo paralelo"), L.t("As threads do jogo rodam ao mesmo tempo: alto uso da CPU/GPU, som sem atraso e ")
                + L.t("FPS máximo em aparelhos multicore."), "parallel_mode", true);
        int nCores = Runtime.getRuntime().availableProcessors();
        String defJt = String.valueOf(nCores >= 8 ? 4 : (nCores >= 4 ? 4 : 2));
        String jt = ini.get("CPU", "JobThread", defJt);
        String[] jobVals = {"1", "2", "3", "4", "5", "6", "7", "8"};
        String[] jobNames = {"1", "2", "3", "4", "5", "6", "7", "8 (" + L.t("todos") + ")"};
        choiceIni(L.t("Threads de trabalho do jogo"), L.t("Workers do motor do jogo (física, animação, efeitos)."),
                jobNames, jobVals, "CPU", "JobThread", jt);
    }

    // ------------------------------------------------------------------ mods, saves, idioma

    private static final int REQ_ADD_MOD = 4102;

    private void buildMods() {
        section(L.t("Mods"));
        note(L.t("Um mod é um arquivo .zip ou .rar com a pasta nativePC_MT. Toque em Adicionar mod, escolha o arquivo e o ")
                + L.t("launcher faz o resto. Ao ligar um mod, os arquivos dele são copiados para o jogo; ao desligar, os originais voltam. ")
                + L.t("Os originais que um mod troca ficam sempre guardados em backup."));
        action(L.t("Adicionar mod"), L.t("Escolha um arquivo .zip ou .rar."), this::pickMod);
        java.util.List<ModManager.Mod> mods = ModManager.list(this);
        if (mods.isEmpty()) {
            note(L.t("Nenhum mod ainda. Use Adicionar mod, ou copie a pasta do mod para ") + ModManager.modsDir(this).getAbsolutePath());
        } else {
            section(L.t("Seus mods"));
            note(L.t("Se dois mods trazem o mesmo arquivo, vale o que está mais acima: use ▲ e ▼ para mudar a prioridade."));
        }
        for (ModManager.Mod m : mods) {
            String sub = !m.valid ? L.t("Pasta inválida: falta nativePC_MT/ dentro dela")
                    : m.description + (m.authors.isEmpty() ? "" : (m.description.isEmpty() ? "" : "\n") + L.t("Créditos: ") + m.authors);
            LinearLayout c = card(m.folder, sub);
            int idx = mods.indexOf(m);
            if (mods.size() > 1) {   // o de cima vence quando dois mods têm o mesmo arquivo
                c.addView(moveButton("▲", idx > 0, () -> { ModManager.move(this, m.folder, -1); runMods(null, null); }));
                c.addView(moveButton("▼", idx < mods.size() - 1, () -> { ModManager.move(this, m.folder, 1); runMods(null, null); }));
            }
            c.addView(moveButton("✕", true, () -> confirmRemoveMod(m)));
            Switch sw = new Switch(this);
            sw.setChecked(m.enabled);
            sw.setEnabled(m.valid);
            sw.setOnCheckedChangeListener((b, on) -> {
                ModManager.setEnabled(this, m.folder, on);
                runMods(() -> ModManager.setEnabled(this, m.folder, !on), null);
            });
            c.addView(sw);
        }
        long bk = ModInstaller.backupSize(this);
        note(L.t("Pasta dos mods: ") + ModManager.modsDir(this).getAbsolutePath()
                + "\n" + L.t("Backup dos originais: ") + ModInstaller.backupDir(this).getAbsolutePath()
                + (bk > 0 ? " (" + GameStorage.formatSize(bk) + ")" : ""));
    }

    private void pickMod() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("*/*");
        i.putExtra(Intent.EXTRA_MIME_TYPES, new String[]{"application/zip", "application/x-zip-compressed",
                "application/vnd.rar", "application/x-rar-compressed", "application/x-rar", "application/octet-stream"});
        try {
            startActivityForResult(i, REQ_ADD_MOD);
        } catch (RuntimeException e) {
            Toast.makeText(this, L.t("Não achei um seletor de arquivos."), Toast.LENGTH_LONG).show();
        }
    }

    /** Põe o jogo de acordo com os mods ligados, com a barra de progresso. {@code onFail}/{@code onOk} rodam na tela. */
    private void runMods(Runnable onFail, Runnable onOk) {
        if (ModInstaller.busy()) {
            Toast.makeText(this, L.t("Já há uma troca de arquivos em andamento."), Toast.LENGTH_SHORT).show();
            showTab(tab);
            return;
        }
        if (!ModInstaller.pending(this)) {
            if (onOk != null) onOk.run();
            showTab(tab);
            return;
        }
        ModProgressDialog pd = new ModProgressDialog(this, L.t("Passando os arquivos do mod para o jogo…"));
        ModInstaller.apply(this, new ModInstaller.Callback() {
            @Override public void onProgress(String title, int permille, String file) { pd.update(title, permille, file); }
            @Override public void onDone(String error) {
                pd.dismiss();
                runOnUiThread(() -> {
                    if (error != null) {
                        Toast.makeText(SettingsActivity.this, error, Toast.LENGTH_LONG).show();
                        if (onFail != null) onFail.run();
                    } else if (onOk != null) onOk.run();
                    if (!isFinishing() && !isDestroyed()) showTab(tab);
                });
            }
        });
    }

    private void confirmRemoveMod(ModManager.Mod m) {
        new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle(L.t("Remover mod"))
                .setMessage(L.t("Remover este mod: ") + m.folder + "\n" + L.t("Os arquivos originais que ele trocou voltam para o jogo."))
                .setPositiveButton(L.t("Remover"), (d, w) -> {
                    ModManager.setEnabled(this, m.folder, false);
                    runMods(null, () -> new Thread(() -> {
                        ModInstaller.removeMod(this, m.folder);
                        runOnUiThread(() -> { if (!isFinishing() && !isDestroyed()) showTab(tab); });
                    }, "re5-mod-remove").start());
                })
                .setNegativeButton(L.t("Cancelar"), null).show();
    }

    private void addModFrom(Uri uri) {
        ModProgressDialog pd = new ModProgressDialog(this, L.t("Extraindo o mod…"));
        ModInstaller.importArchive(this, uri, new ModInstaller.Callback() {
            @Override public void onProgress(String title, int permille, String file) { pd.update(title, permille, file); }
            @Override public void onDone(String error) {
                pd.dismiss();
                runOnUiThread(() -> {
                    Toast.makeText(SettingsActivity.this, error != null ? error : L.t("Mod adicionado. Ligue a chave para usar."),
                            Toast.LENGTH_LONG).show();
                    if (!isFinishing() && !isDestroyed()) showTab(tab);
                });
            }
        });
    }

    private TextView moveButton(String glyph, boolean enabled, Runnable r) {
        TextView b = text(glyph, 18, enabled ? TEXT : TEXT_DIM, true);
        b.setPadding(dp(10), dp(6), dp(10), dp(6));
        b.setAlpha(enabled ? 1f : 0.3f);
        if (enabled) b.setOnClickListener(v -> r.run());
        return b;
    }

    private static final int REQ_SAVE_DIR = 4103;

    private void buildSaves() {
        section(L.t("Saves"));
        long[] st = SaveSync.stats(this);
        card(L.t("No jogo agora"), st[0] > 0 ? st[0] + " " + L.t("arquivos") + " · " + String.format(Locale.US, "%.2f MB", st[1] / 1048576.0)
                : L.t("Nenhum save ainda"));
        section(L.t("Pasta externa"));
        File ext = SaveSync.externalDir(this);
        note(L.t("Escolha uma pasta fora do app: os saves são copiados para lá quando você sai do jogo e voltam ao abrir. ")
                + L.t("Ela não é apagada com o jogo nem ao desinstalar; também serve para exportar e importar os saves."));
        action(L.t("Escolher a pasta dos saves"), ext != null ? ext.getAbsolutePath() : L.t("Nenhuma pasta escolhida"), this::pickSaveDir);
        if (ext != null) {
            action(L.t("Exportar agora"), L.t("Copia os saves do jogo para a pasta."), () -> syncNow(false));
            action(L.t("Importar agora"), L.t("Copia da pasta para o jogo o que for mais novo."), () -> syncNow(true));
            action(L.t("Parar de usar a pasta"), L.t("Os arquivos que já estão nela ficam como estão."), () -> {
                SaveSync.setExternalDir(this, null);
                showTab(tab);
            });
        }
        section(L.t("Apagar"));
        action(L.t("Apagar os saves do jogo"), L.t("Não apaga a pasta externa. Não dá para desfazer sem ela."), this::confirmDeleteSaves);
    }

    private void pickSaveDir() {
        if (!SaveSync.hasAccess()) {
            Toast.makeText(this, L.t("Permita o acesso a todos os arquivos para usar uma pasta externa."), Toast.LENGTH_LONG).show();
            try {
                startActivity(new Intent(android.provider.Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, Uri.parse("package:" + getPackageName())));
            } catch (RuntimeException e) {
                startActivity(new Intent(android.provider.Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
            }
            return;
        }
        try {
            startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), REQ_SAVE_DIR);
        } catch (RuntimeException e) {
            Toast.makeText(this, L.t("Não achei um seletor de arquivos."), Toast.LENGTH_LONG).show();
        }
    }

    /** Exporta (jogo -> pasta) ou importa (pasta -> jogo). */
    private void syncNow(boolean toGame) {
        new Thread(() -> {
            int n = toGame ? SaveSync.pull(this) : SaveSync.push(this);
            runOnUiThread(() -> {
                Toast.makeText(this, n < 0 ? L.t("Não consegui copiar os saves")
                        : n + " " + L.t("arquivos copiados"), Toast.LENGTH_LONG).show();
                if (!isFinishing() && !isDestroyed()) showTab(tab);
            });
        }, "re5-save-sync").start();
    }

    private void confirmDeleteSaves() {
        new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle(L.t("Apagar os saves do jogo"))
                .setMessage(L.t("Isso apaga os saves que estão no jogo e não dá para desfazer. A pasta externa não é apagada."))
                .setPositiveButton(L.t("Apagar"), (d, w) -> {
                    for (File r : SaveSync.roots(this)) GameStorage.deleteTree(r);
                    showTab(tab);
                })
                .setNegativeButton(L.t("Cancelar"), null).show();
    }

    private void buildLanguage() {
        section(L.t("Idioma"));
        String[] langs = new String[L.NAMES.length];
        for (int i = 0; i < langs.length; i++) langs[i] = i < 2 ? L.t(L.NAMES[i]) : L.NAMES[i];
        row(L.t("Idioma do app"), langs[L.savedIndex(this)], v -> new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle(L.t("Idioma"))
                .setSingleChoiceItems(langs, L.savedIndex(this), (d, w) -> {
                    L.save(this, w);
                    d.dismiss();
                    recreate();
                }).show());
    }

    private void buildAdvanced() {
        section(L.t("Variáveis do runtime"));
        note(L.t("Uma por linha, ex.: RE5_FPS_LOG=1 ou RE5_CPUS=4. Vai para re5_env.txt na pasta do jogo. Deixe vazio no uso ")
                + L.t("normal; as opções das outras abas vencem estas."));
        File envFile = new File(GameStorage.gameDir(this), "re5_env.txt");
        EditText edit = new EditText(this);
        edit.setText(readText(envFile));
        edit.setHint("RE5_FPS_LOG=1");
        edit.setTextColor(TEXT);
        edit.setHintTextColor(TEXT_DIM);
        edit.setMinLines(5);
        edit.setGravity(Gravity.TOP);
        edit.setBackground(box(SURFACE_2));
        edit.setPadding(dp(12), dp(10), dp(12), dp(10));
        content.addView(edit, rowLp());
        action(L.t("Salvar variáveis"), "", () -> {
            writeEnv(envFile, edit.getText().toString());
            Toast.makeText(this, L.t("re5_env.txt salvo"), Toast.LENGTH_SHORT).show();
        });
    }

    // ------------------------------------------------------------------ linhas

    private void confirmClearCaches() {
        new AlertDialog.Builder(this)
                .setTitle(L.t("Apagar caches?"))
                .setMessage(L.t("Shaders, pipelines e texturas convertidas serão refeitos no próximo arranque (a primeira partida fica mais lenta). O jogo e os saves não são tocados."))
                .setNegativeButton(L.t("Cancelar"), null)
                .setPositiveButton(L.t("Apagar"), (d, w) -> {
                    long freed = 0;
                    for (String n : new String[]{"vk2", "dxvk", "mesa"}) {
                        File f = new File(getCacheDir(), n);
                        freed += treeSize(f);
                        if (f.exists()) GameStorage.deleteTree(f);
                    }
                    Toast.makeText(this, L.t("Caches apagados: ") + (freed >> 20) + " MB", Toast.LENGTH_LONG).show();
                }).show();
    }

    private static long treeSize(File f) {
        if (f == null || !f.exists()) return 0;
        if (f.isFile()) return f.length();
        long t = 0;
        File[] kids = f.listFiles();
        if (kids != null) for (File k : kids) t += treeSize(k);
        return t;
    }

    private void section(String title) {
        TextView t = text(title.toUpperCase(Locale.ROOT), 12, RED, true);
        t.setLetterSpacing(0.1f);
        t.setPadding(dp(4), dp(18), 0, dp(6));
        content.addView(t);
    }

    private void note(String s) {
        TextView t = text(s, 13, TEXT_DIM, false);
        t.setPadding(dp(4), dp(4), dp(4), dp(8));
        content.addView(t);
    }

    private LinearLayout card(String title, String desc) {
        LinearLayout c = new LinearLayout(this);
        c.setOrientation(LinearLayout.HORIZONTAL);
        c.setGravity(Gravity.CENTER_VERTICAL);
        c.setPadding(dp(16), dp(14), dp(16), dp(14));
        c.setBackground(box(SURFACE));
        LinearLayout txt = new LinearLayout(this);
        txt.setOrientation(LinearLayout.VERTICAL);
        txt.addView(text(title, 15, TEXT, true));
        if (desc != null && !desc.isEmpty()) {
            TextView d = text(desc, 12, TEXT_DIM, false);
            d.setPadding(0, dp(3), 0, 0);
            txt.addView(d);
        }
        c.addView(txt, new LinearLayout.LayoutParams(0, -2, 1f));
        content.addView(c, rowLp());
        return c;
    }

    private void row(String title, String value, View.OnClickListener l) {
        LinearLayout c = card(title, "");
        TextView v = text(value + "  ›", 13, TEXT_DIM, false);
        c.addView(v);
        c.setOnClickListener(l);
    }

    private void action(String title, String desc, Runnable r) {
        LinearLayout c = card(title, desc);
        c.addView(text("›", 22, TEXT_DIM, false));
        c.setOnClickListener(v -> r.run());
    }

    private void disabledRow(String title, String reason) {
        LinearLayout c = card(title, reason);
        c.setAlpha(0.55f);
        c.addView(text("—", 15, TEXT_DIM, false));
    }

    private void switchPref(String title, String desc, String key, boolean def) {
        LinearLayout c = card(title, desc);
        Switch s = new Switch(this);
        s.setChecked(prefs.getBoolean(key, def));
        s.setOnCheckedChangeListener((b, on) -> prefs.edit().putBoolean(key, on).apply());
        c.addView(s);
        c.setOnClickListener(v -> s.toggle());
    }

    /** Como switchPref, mas refaz a aba (opções que dependem desta). */
    private void switchPrefReload(String title, String desc, String key, boolean def) {
        LinearLayout c = card(title, desc);
        Switch s = new Switch(this);
        s.setChecked(prefs.getBoolean(key, def));
        s.setOnCheckedChangeListener((b, on) -> {
            prefs.edit().putBoolean(key, on).apply();
            showTab(tab);
        });
        c.addView(s);
        c.setOnClickListener(v -> s.toggle());
    }

    private void hudItem(String title, int bit, int items) {
        LinearLayout c = card(title, "");
        Switch s = new Switch(this);
        s.setChecked((items & bit) != 0);
        s.setOnCheckedChangeListener((b, on) -> {
            int cur = prefs.getInt("hud_items", HudPrefs.DEFAULT_ITEMS);
            prefs.edit().putInt("hud_items", on ? cur | bit : cur & ~bit).apply();
        });
        c.addView(s);
        c.setOnClickListener(v -> s.toggle());
    }

    /** Controle deslizante gravado como float (valor / div). */
    private void sliderPref(String title, String desc, String key, int min, int max, float div, float def, String unit) {
        LinearLayout c = card(title, desc);
        c.setOrientation(LinearLayout.VERTICAL);
        c.setGravity(Gravity.START);
        // O bloco do título nasceu com largura 0 e peso 1 (cartão horizontal); no vertical isso escondia o texto e esticava o cartão.
        c.getChildAt(0).setLayoutParams(new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        TextView value = text("", 13, TEXT, true);
        SeekBar sb = new SeekBar(this);
        sb.setMax(max - min);
        int cur = Math.round(prefs.getFloat(key, def) * div);
        sb.setProgress(Math.max(0, Math.min(max - min, cur - min)));
        Runnable upd = () -> value.setText(String.format(Locale.US, "%d%s", sb.getProgress() + min, unit));
        upd.run();
        sb.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar s, int p, boolean u) {
                upd.run();
                if (u) prefs.edit().putFloat(key, (p + min) / div).apply();
            }
            @Override public void onStartTrackingTouch(SeekBar s) {}
            @Override public void onStopTrackingTouch(SeekBar s) {}
        });
        c.addView(value);
        c.addView(sb, new LinearLayout.LayoutParams(-1, -2));
    }

    private void choicePref(String title, String desc, String[] names, String[] values, String key) {
        String cur = prefs.getString(key, "");
        choice(title, desc, names, values, cur, v -> prefs.edit().putString(key, v).apply());
    }

    private void choiceIni(String title, String desc, String[] names, String[] values, String section, String key, String cur) {
        choice(title, desc, names, values, cur, v -> {
            ini.set(section, key, v);
            if (!ini.save()) Toast.makeText(this, L.t("Não consegui gravar o config.ini"), Toast.LENGTH_LONG).show();
        });
    }

    private interface Setter { void set(String v); }

    private void choice(String title, String desc, String[] names, String[] values, String cur, Setter setter) {
        int sel = 0;
        for (int i = 0; i < values.length; i++) if (values[i].equalsIgnoreCase(cur)) sel = i;
        LinearLayout c = card(title, desc);
        TextView v = text(names[sel] + "  ›", 13, TEXT_DIM, false);
        v.setMaxWidth(dp(150));
        v.setGravity(Gravity.END);
        c.addView(v);
        final int selected = sel;
        c.setOnClickListener(x -> new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle(title)
                .setSingleChoiceItems(names, selected, (d, w) -> {
                    setter.set(values[w]);
                    d.dismiss();
                    showTab(tab);
                }).show());
    }

    // ------------------------------------------------------------------ utilidades

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQ_SAVE_DIR && resultCode == RESULT_OK && data != null && data.getData() != null) {
            File dir = SaveSync.pathFromTree(data.getData());
            if (dir == null) {
                Toast.makeText(this, L.t("Não consegui usar essa pasta."), Toast.LENGTH_LONG).show();
                return;
            }
            SaveSync.setExternalDir(this, dir);
            new Thread(() -> {   // junta os dois lados: o que for mais novo vence em cada arquivo
                int a = SaveSync.pull(this), b = SaveSync.push(this);
                runOnUiThread(() -> {
                    Toast.makeText(this, a < 0 || b < 0 ? L.t("Não consegui copiar os saves") : L.t("Pasta escolhida: ") + dir.getAbsolutePath(), Toast.LENGTH_LONG).show();
                    if (!isFinishing() && !isDestroyed()) showTab(tab);
                });
            }, "re5-save-sync").start();
            return;
        }
        if (requestCode == REQ_ADD_MOD && resultCode == RESULT_OK && data != null && data.getData() != null) {
            addModFrom(data.getData());
            return;
        }
    }

    private static String[] trAll(String[] a) {
        String[] o = new String[a.length];
        for (int i = 0; i < a.length; i++) o[i] = L.t(a[i]);
        return o;
    }

    private static String readText(File f) {
        try (BufferedReader br = new BufferedReader(new FileReader(f))) {
            StringBuilder sb = new StringBuilder();
            String line;
            while ((line = br.readLine()) != null) sb.append(line).append('\n');
            return sb.toString().trim();
        } catch (Exception e) {
            return "";
        }
    }

    private void writeEnv(File f, String text) {
        String t = text.trim();
        try {
            if (t.isEmpty()) {
                //noinspection ResultOfMethodCallIgnored
                f.delete();
                return;
            }
            try (FileWriter w = new FileWriter(f)) {
                w.write(t + "\n");
            }
        } catch (Exception e) {
            Toast.makeText(this, L.t("Não consegui gravar re5_env.txt: ") + e.getMessage(), Toast.LENGTH_LONG).show();
        }
    }

    private GradientDrawable box(int color) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(color);
        d.setCornerRadius(dp(14));
        d.setStroke(dp(1), STROKE);
        return d;
    }

    private LinearLayout.LayoutParams rowLp() {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.topMargin = dp(8);
        return lp;
    }

    private TextView text(String s, int sp, int color, boolean bold) {
        TextView t = new TextView(this);
        t.setText(s);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp);
        t.setTextColor(color);
        t.setTypeface(Typeface.create(bold ? "sans-serif-medium" : "sans-serif", bold ? Typeface.BOLD : Typeface.NORMAL));
        return t;
    }

    private int dp(float v) {
        return Math.round(TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v, getResources().getDisplayMetrics()));
    }

    static Intent open(Context c, int tab) {
        return new Intent(c, SettingsActivity.class).putExtra(EXTRA_TAB, tab);
    }
}
