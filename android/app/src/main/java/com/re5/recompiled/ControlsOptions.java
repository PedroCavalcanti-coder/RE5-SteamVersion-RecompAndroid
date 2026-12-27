package com.re5.recompiled;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.content.SharedPreferences;
import android.util.TypedValue;
import android.view.View;
import android.widget.CheckBox;
import android.widget.LinearLayout;
import android.widget.RadioButton;
import android.widget.RadioGroup;
import android.widget.ScrollView;
import android.widget.SeekBar;
import android.widget.TextView;

import java.util.Locale;

/**
 * Opções dos controles na tela (prefs "re5_settings"), usadas pelo painel lateral do jogo
 * ({@link TouchPanel}, aberto pelo botão voltar), pelo diálogo do editor de layout e pelo launcher.
 * {@link #buildContent} monta a lista de opções uma vez só para os dois lugares: cada mudança é gravada
 * na hora e avisada ao {@link Listener} (o painel repassa ao runtime nativo por JNI, o editor à View).
 * {@link #apply} passa tudo para um {@link TouchControlsView} (modo clássico).
 *
 * Nada aqui roda por quadro: só reage ao dedo no painel.
 */
public final class ControlsOptions {

    public static final String PREFS = "re5_settings";

    /** Botões que o usuário pode esconder (id do layout, texto). O analógico não esconde. */
    static final String[][] BUTTONS = {
            {"dpad", "Setas (atalhos de item)"}, {"fire", "Atirar"}, {"aim", "Mirar"}, {"run", "Correr"},
            {"reload", "Recarregar"}, {"knife", "Faca"}, {"action", "Ação"}, {"partner", "Parceiro"},
            {"inventory", "Inventário"}, {"map", "Mapa"}, {"qturn", "Virada rápida"}, {"switch", "Troca"},
            {"pause", "Pausa"}};

    /** Chamado a cada mudança, depois de gravar: opção nativa (re5_tui_set_option) e valor. */
    public interface Listener {
        void onChange(String option, float value);
    }

    private ControlsOptions() {}

    public static void apply(Context ctx, TouchControlsView v) {
        SharedPreferences p = ctx.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
        v.setXboxStyle(PadStyle.isXbox(p.getString(PadStyle.PREF, "")));   // antes de esconder botões: recria a lista
        v.setControlsEnabled(p.getBoolean("touch_enabled", true));
        v.setControlsOpacity(p.getFloat("touch_opacity", 0.85f));
        v.setControlsScale(p.getFloat("touch_scale", 1.0f));
        v.setLookSensitivity(p.getFloat("touch_look_sens", 1.0f));
        v.setInvertY(p.getBoolean("touch_invert_y", false));
        v.setVibration(p.getBoolean("touch_vibration", true));
        v.setMenuButtons(p.getBoolean("touch_menu_buttons", false));
        v.setHideWithPad(p.getBoolean("touch_autohide_pad", false));
        v.setStickOptions(p.getBoolean("touch_stick_fixed", false), p.getFloat("touch_stick_dead", 0.10f),
                p.getFloat("touch_stick_curve", 1.0f), p.getFloat("touch_stick_size", 1.0f));
        for (String[] b : BUTTONS) v.setButtonHidden(b[0], p.getBoolean("touch_hide_" + b[0], false));
        for (PadStyle.Def d : PadStyle.XBOX_360) v.setButtonHidden(d.id, p.getBoolean("touch_hide_" + d.id, false));
    }

    /** Diálogo com as opções (editor de layout): cada mudança vale na hora; onSaved roda ao fechar. */
    public static void show(Activity a, Runnable onSaved) {
        ScrollView scroll = new ScrollView(a);
        scroll.addView(buildContent(a, null, false));
        new AlertDialog.Builder(a, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle(L.t("Opções dos controles"))
                .setView(scroll)
                .setPositiveButton(L.t("Fechar"), null)
                .setOnDismissListener(d -> {
                    if (onSaved != null) onSaved.run();
                })
                .show();
    }

    /** Todas as opções numa coluna (l pode ser null: só grava as prefs). compact: margens menores (painel lateral). */
    static LinearLayout buildContent(Context c, Listener l, boolean compact) {
        SharedPreferences p = c.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
        LinearLayout col = new LinearLayout(c);
        col.setOrientation(LinearLayout.VERTICAL);
        int pad = dp(c, compact ? 14 : 20);
        col.setPadding(pad, dp(c, 8), pad, dp(c, 12));

        col.addView(heading(c, L.t("Estilo dos controles")));
        final LinearLayout visible = new LinearLayout(c);
        visible.setOrientation(LinearLayout.VERTICAL);
        RadioGroup style = new RadioGroup(c);
        RadioButton re5 = radio(c, L.t("Ícones do RE5 (padrão)"));
        RadioButton xbox = radio(c, L.t("Controle do Xbox 360"));
        style.addView(re5);
        style.addView(xbox);
        (PadStyle.isXbox(p.getString(PadStyle.PREF, "")) ? xbox : re5).setChecked(true);
        style.setOnCheckedChangeListener((g, id) -> {
            boolean x = id == xbox.getId();
            p.edit().putString(PadStyle.PREF, x ? PadStyle.XBOX : "").apply();
            if (l != null) {
                l.onChange("style", x ? 1f : 0f);
                // a lista de controles foi recriada: repassa os escondidos do estilo novo
                for (String[] b : buttons(x)) l.onChange("hide_" + b[0], p.getBoolean("touch_hide_" + b[0], false) ? 1f : 0f);
            }
            fillVisible(c, visible, p, l, x);
        });
        col.addView(style);

        check(c, col, p, l, L.t("Mostrar os controles na tela"), "touch_enabled", "enabled", true);
        // Transparência: 1% quase invisível ... 100% o máximo (os botões têm fundo translúcido de propósito)
        slider(c, col, p, l, L.t("Opacidade dos controles"), "touch_opacity", "opacity", 1, 100, 100f, 0.85f, "%");
        slider(c, col, p, l, L.t("Tamanho de todos os botões"), "touch_scale", "scale", 60, 160, 100f, 1f, "%");
        check(c, col, p, l, L.t("Vibrar ao tocar nos botões"), "touch_vibration", "vibration", true);

        col.addView(heading(c, L.t("Analógico")));
        RadioGroup mode = new RadioGroup(c);
        RadioButton floating = radio(c, L.t("Flutuante (nasce onde você toca)"));
        RadioButton fixed = radio(c, L.t("Fixo (sempre no mesmo lugar)"));
        mode.addView(floating);
        mode.addView(fixed);
        (p.getBoolean("touch_stick_fixed", false) ? fixed : floating).setChecked(true);
        mode.setOnCheckedChangeListener((g, id) -> {
            boolean f = id == fixed.getId();
            p.edit().putBoolean("touch_stick_fixed", f).apply();
            if (l != null) l.onChange("stick_mode", f ? 1f : 0f);
        });
        col.addView(mode);
        slider(c, col, p, l, L.t("Zona morta"), "touch_stick_dead", "stick_dead", 0, 40, 100f, 0.10f, "%");
        slider(c, col, p, l, L.t("Curva de resposta (menor = mais sensível)"), "touch_stick_curve", "stick_curve", 50, 200, 100f, 1f, "%");
        slider(c, col, p, l, L.t("Tamanho do analógico"), "touch_stick_size", "stick_size", 50, 200, 100f, 1f, "%");

        col.addView(heading(c, L.t("Câmera")));
        slider(c, col, p, l, L.t("Sensibilidade da câmera"), "touch_look_sens", "look_sens", 30, 400, 100f, 1f, "%");
        check(c, col, p, l, L.t("Inverter o eixo vertical da câmera"), "touch_invert_y", "invert_y", false);

        col.addView(heading(c, L.t("Nos menus do jogo")));
        RadioGroup menu = new RadioGroup(c);
        RadioButton byTouch = radio(c, L.t("Toque direto na tela (toque no item)"));
        RadioButton byButtons = radio(c, L.t("Botões (setas ou analógico + OK / Voltar)"));
        menu.addView(byTouch);
        menu.addView(byButtons);
        (p.getBoolean("touch_menu_buttons", false) ? byButtons : byTouch).setChecked(true);
        menu.setOnCheckedChangeListener((g, id) -> {
            boolean b = id == byButtons.getId();
            p.edit().putBoolean("touch_menu_buttons", b).apply();
            if (l != null) l.onChange("menu_buttons", b ? 1f : 0f);
        });
        col.addView(menu);

        col.addView(heading(c, L.t("Botões visíveis")));
        fillVisible(c, visible, p, l, PadStyle.isXbox(p.getString(PadStyle.PREF, "")));
        col.addView(visible);

        col.addView(heading(c, L.t("Controle físico")));
        check(c, col, p, l, L.t("Esconder quando usar um controle físico"), "touch_autohide_pad", "hide_with_pad", false);
        return col;
    }

    /** Botões que dá para esconder em cada estilo (o analógico esquerdo não esconde). */
    static String[][] buttons(boolean xbox) {
        if (!xbox) return BUTTONS;
        java.util.List<String[]> r = new java.util.ArrayList<>();
        for (PadStyle.Def d : PadStyle.XBOX_360) if (d.kind != PadStyle.LSTICK) r.add(new String[]{d.id, d.name});
        return r.toArray(new String[0][]);
    }

    private static void fillVisible(Context c, LinearLayout col, SharedPreferences p, Listener l, boolean xbox) {
        col.removeAllViews();
        for (String[] b : buttons(xbox)) {
            // a pref guarda "escondido": a caixa marcada = botão visível
            CheckBox cb = new CheckBox(c);
            cb.setText(L.t(b[1]));
            cb.setTextColor(0xFFF3F4F6);
            cb.setTextSize(13);
            cb.setChecked(!p.getBoolean("touch_hide_" + b[0], false));
            cb.setOnCheckedChangeListener((v, on) -> {
                p.edit().putBoolean("touch_hide_" + b[0], !on).apply();
                if (l != null) l.onChange("hide_" + b[0], on ? 0f : 1f);
            });
            col.addView(cb);
        }
    }

    // ------------------------------------------------------------------ peças de interface

    static int dp(Context c, float v) {
        return Math.round(TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v, c.getResources().getDisplayMetrics()));
    }

    private static TextView heading(Context c, String t) {
        TextView v = new TextView(c);
        v.setText(t);
        v.setTextColor(0xFF38BDF8);
        v.setTextSize(12);
        v.setAllCaps(true);
        v.setPadding(0, dp(c, 16), 0, dp(c, 2));
        return v;
    }

    private static TextView label(Context c, String t) {
        TextView v = new TextView(c);
        v.setText(t);
        v.setTextColor(0xFFE5E7EB);
        v.setTextSize(14);
        v.setPadding(0, dp(c, 10), 0, dp(c, 2));
        return v;
    }

    private static void check(Context c, LinearLayout col, SharedPreferences p, Listener l, String t, String pref,
                              String option, boolean def) {
        CheckBox b = new CheckBox(c);
        b.setText(t);
        b.setTextColor(0xFFF3F4F6);
        b.setChecked(p.getBoolean(pref, def));
        b.setOnCheckedChangeListener((v, on) -> {
            p.edit().putBoolean(pref, on).apply();
            if (l != null) l.onChange(option, on ? 1f : 0f);
        });
        col.addView(b);
    }

    private static RadioButton radio(Context c, String t) {
        RadioButton r = new RadioButton(c);
        r.setText(t);
        r.setTextColor(0xFFF3F4F6);
        r.setId(View.generateViewId());
        return r;
    }

    /** Controle deslizante de min a max (o progresso guarda valor - min); a pref guarda valor / div. */
    private static void slider(Context c, LinearLayout col, SharedPreferences p, Listener l, String title, String pref,
                               String option, int min, int max, float div, float def, String unit) {
        TextView lb = label(c, "");
        SeekBar s = new SeekBar(c);
        s.setMax(max - min);
        int v0 = Math.round(p.getFloat(pref, def) * div);
        s.setProgress(Math.max(0, Math.min(max - min, v0 - min)));
        lb.setText(String.format(Locale.US, "%s: %d%s", title, s.getProgress() + min, unit));
        s.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override
            public void onProgressChanged(SeekBar sb, int pr, boolean fromUser) {
                lb.setText(String.format(Locale.US, "%s: %d%s", title, pr + min, unit));
                if (!fromUser) return;
                float v = (pr + min) / div;
                if (l != null) l.onChange(option, v);   // ao vivo: o jogo mostra a mudança enquanto arrasta
            }

            @Override public void onStartTrackingTouch(SeekBar sb) {}

            @Override
            public void onStopTrackingTouch(SeekBar sb) {   // grava só ao soltar (uma escrita por ajuste)
                float v = (sb.getProgress() + min) / div;
                p.edit().putFloat(pref, v).apply();
            }
        });
        col.addView(lb);
        col.addView(s);
    }
}
