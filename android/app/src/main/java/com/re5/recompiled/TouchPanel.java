package com.re5.recompiled;

import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.util.DisplayMetrics;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

/**
 * Painel lateral das configurações dos controles na tela, como nos emuladores: abre e fecha com o botão
 * voltar do aparelho (e o gesto de voltar), pelo {@link GameActivity}. O jogo continua rodando por
 * baixo (não pausa) e não recebe toque enquanto o painel está aberto; o voltar NUNCA fecha o jogo.
 *
 * Custo: a View só é criada na primeira abertura e é tirada da tela ao fechar; nada roda por quadro.
 * Cada opção mexida é gravada nas prefs ("re5_settings") e mandada ao toque nativo por JNI
 * ({@link org.libsdl.app.SDLActivity#nativeTouchOption}), ou à {@link TouchControlsView} no modo clássico,
 * para o efeito aparecer ao vivo (por exemplo, a transparência dos botões enquanto o controle desliza).
 */
final class TouchPanel {

    interface Host {
        /** Opção ao vivo (mesma chave do arquivo de layout do runtime). */
        void onOption(String option, float value);

        /** Abre o editor de posição e tamanho dos botões. */
        void onEditLayout();

        /** Voltar ao layout padrão dos botões. */
        void onResetLayout();

        /** O painel abriu (true) ou fechou (false). */
        void onPanelState(boolean open);

        /** Sair do jogo (já confirmado). */
        void onQuit();
    }

    private static final String PREF_SIDE = "touch_panel_side";   // 0 direita, 1 esquerda

    private final Context ctx;
    private final ViewGroup parent;
    private final Host host;
    private final SharedPreferences prefs;
    private FrameLayout root;
    private boolean showing;

    TouchPanel(Context ctx, ViewGroup parent, Host host) {
        this.ctx = ctx;
        this.parent = parent;
        this.host = host;
        this.prefs = ctx.getSharedPreferences(ControlsOptions.PREFS, Context.MODE_PRIVATE);
    }

    boolean isShowing() { return showing; }

    void toggle() {
        if (showing) hide();
        else show();
    }

    void show() {
        if (showing) return;
        showing = true;
        host.onPanelState(true);
        root = build();
        parent.addView(root, new ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        View panel = root.getChildAt(0);
        float from = (prefs.getInt(PREF_SIDE, 0) == 0 ? 1 : -1) * dp(40);
        panel.setTranslationX(from);
        panel.setAlpha(0f);
        panel.animate().translationX(0f).alpha(1f).setDuration(140).start();
    }

    void hide() {
        if (!showing) return;
        showing = false;
        final FrameLayout r = root;
        root = null;
        host.onPanelState(false);
        if (r != null) {
            View panel = r.getChildAt(0);
            panel.animate().alpha(0f).setDuration(100).withEndAction(() -> parent.removeView(r)).start();
        }
    }

    // ------------------------------------------------------------------ montagem

    private FrameLayout build() {
        DisplayMetrics dm = ctx.getResources().getDisplayMetrics();
        int width = Math.min(dp(340), Math.round(dm.widthPixels * 0.5f));
        boolean left = prefs.getInt(PREF_SIDE, 0) == 1;

        FrameLayout scrim = new FrameLayout(ctx);
        scrim.setBackgroundColor(0x22000000);   // quase transparente: a opacidade dos botões se vê ao vivo
        scrim.setClickable(true);                // engole o toque: o jogo não recebe nada por baixo
        scrim.setOnClickListener(v -> hide());

        LinearLayout panel = new LinearLayout(ctx);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setClickable(true);
        GradientDrawable bg = new GradientDrawable();
        bg.setColor(0xF20B1220);
        bg.setStroke(dp(1), 0x44FFFFFF);
        panel.setBackground(bg);
        FrameLayout.LayoutParams plp = new FrameLayout.LayoutParams(width, ViewGroup.LayoutParams.MATCH_PARENT,
                left ? Gravity.START : Gravity.END);
        scrim.addView(panel, plp);

        panel.addView(header(scrim, panel));

        ScrollView scroll = new ScrollView(ctx);
        scroll.setFillViewport(false);
        LinearLayout col = ControlsOptions.buildContent(ctx, host::onOption, true);
        col.addView(sectionTitle(L.t("Layout dos botões")));
        col.addView(button(L.t("Editar posição e tamanho"), 0xFF1E3A8A, v -> {
            hide();
            host.onEditLayout();
        }));
        col.addView(button(L.t("Restaurar posições padrão"), 0xFF334155, v -> confirm(
                L.t("Voltar os botões às posições e tamanhos de fábrica?"), host::onResetLayout)));
        col.addView(button(L.t("Sair do jogo"), 0xFF7F1D1D, v -> confirm(
                L.t("Sair do jogo? O progresso não salvo será perdido."), host::onQuit)));
        TextView hint = new TextView(ctx);
        hint.setText(L.t("Voltar de novo fecha este painel. O jogo continua rodando."));
        hint.setTextColor(0xFF94A3B8);
        hint.setTextSize(11);
        hint.setPadding(0, dp(12), 0, 0);
        col.addView(hint);
        scroll.addView(col);
        panel.addView(scroll, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f));
        return scrim;
    }

    private View header(final FrameLayout scrim, final LinearLayout panel) {
        LinearLayout row = new LinearLayout(ctx);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setPadding(dp(14), dp(10), dp(8), dp(6));
        TextView title = new TextView(ctx);
        title.setText(L.t("Controles na tela"));
        title.setTextColor(Color.WHITE);
        title.setTextSize(16);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        row.addView(title, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        row.addView(iconButton("⇄", v -> {   // troca o lado do painel
            int side = prefs.getInt(PREF_SIDE, 0) == 0 ? 1 : 0;
            prefs.edit().putInt(PREF_SIDE, side).apply();
            FrameLayout.LayoutParams lp = (FrameLayout.LayoutParams) panel.getLayoutParams();
            lp.gravity = side == 1 ? Gravity.START : Gravity.END;
            panel.setLayoutParams(lp);
        }));
        row.addView(iconButton("✕", v -> hide()));
        return row;
    }

    private TextView iconButton(String s, View.OnClickListener l) {
        TextView t = new TextView(ctx);
        t.setText(s);
        t.setTextColor(Color.WHITE);
        t.setTextSize(18);
        t.setGravity(Gravity.CENTER);
        t.setMinWidth(dp(44));
        t.setMinHeight(dp(44));
        t.setOnClickListener(l);
        return t;
    }

    private TextView sectionTitle(String s) {
        TextView v = new TextView(ctx);
        v.setText(s);
        v.setTextColor(0xFF38BDF8);
        v.setTextSize(12);
        v.setAllCaps(true);
        v.setPadding(0, dp(18), 0, dp(4));
        return v;
    }

    private TextView button(String s, int color, View.OnClickListener l) {
        TextView b = new TextView(ctx);
        b.setText(s);
        b.setTextColor(Color.WHITE);
        b.setTextSize(14);
        b.setGravity(Gravity.CENTER);
        b.setMinHeight(dp(44));
        GradientDrawable d = new GradientDrawable();
        d.setColor(color);
        d.setCornerRadius(dp(10));
        b.setBackground(d);
        b.setOnClickListener(l);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.topMargin = dp(8);
        b.setLayoutParams(lp);
        return b;
    }

    private void confirm(String msg, Runnable yes) {
        new android.app.AlertDialog.Builder(ctx, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setMessage(msg)
                .setPositiveButton(L.t("Sim"), (d, w) -> yes.run())
                .setNegativeButton(L.t("Cancelar"), null)
                .show();
    }

    private int dp(float v) {
        return Math.round(TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v, ctx.getResources().getDisplayMetrics()));
    }
}
