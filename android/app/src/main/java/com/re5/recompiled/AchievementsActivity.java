package com.re5.recompiled;

import android.app.Activity;
import android.graphics.ColorMatrix;
import android.graphics.ColorMatrixColorFilter;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.os.Build;
import android.os.Bundle;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.WindowInsets;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;

import java.util.Map;

/**
 * Tela de conquistas (launcher e menu de configurações): contagem X/70 e a lista, desbloqueadas primeiro com a data,
 * bloqueadas em cinza. Lê o conquistas.txt que o runtime grava (Achievements).
 */
public final class AchievementsActivity extends Activity {

    private static final int BG = 0xFF0A0B0D, SURFACE = 0xFF15171B, STROKE = 0xFF25282E;
    private static final int TEXT = 0xFFF1F1F1, TEXT_DIM = 0xFF9BA1A8, RED = 0xFFC8102E, AMBER = 0xFFE8A33D;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        L.init(this);
        getWindow().setStatusBarColor(BG);
        getWindow().setNavigationBarColor(BG);
    }

    @Override
    protected void onResume() {
        super.onResume();
        build();   // volta do jogo: relê o arquivo
    }

    @Override
    public void onConfigurationChanged(android.content.res.Configuration cfg) {
        super.onConfigurationChanged(cfg);
        build();
    }

    private void build() {
        Map<String, Long> got = Achievements.unlocked(GameStorage.gameDir(this));
        int total = Achievements.count(), done = Achievements.unlockedCount(got);

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(BG);

        LinearLayout header = new LinearLayout(this);
        header.setGravity(Gravity.CENTER_VERTICAL);
        header.setPadding(dp(8), dp(10), dp(16), dp(6));
        TextView back = text("←", 24, TEXT, true);
        back.setPadding(dp(12), dp(4), dp(16), dp(4));
        back.setOnClickListener(v -> finish());
        header.addView(back);
        header.addView(text(L.t("Conquistas"), 22, TEXT, true), new LinearLayout.LayoutParams(0, -2, 1f));
        root.addView(header);

        LinearLayout list = new LinearLayout(this);
        list.setOrientation(LinearLayout.VERTICAL);
        list.setPadding(dp(16), dp(4), dp(16), dp(32));

        // Resumo: troféu, X/70 e a barra.
        LinearLayout sum = box();
        sum.setOrientation(LinearLayout.HORIZONTAL);
        sum.setGravity(Gravity.CENTER_VERTICAL);
        ImageView big = new ImageView(this);
        big.setImageResource(R.drawable.ic_trophy);
        sum.addView(big, new LinearLayout.LayoutParams(dp(56), dp(56)));
        LinearLayout sumText = new LinearLayout(this);
        sumText.setOrientation(LinearLayout.VERTICAL);
        sumText.setPadding(dp(14), 0, 0, 0);
        sumText.addView(text(done + "/" + total, 26, TEXT, true));
        sumText.addView(text(L.t("desbloqueadas"), 13, TEXT_DIM, false));
        ProgressBar bar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        bar.setMax(total);
        bar.setProgress(done);
        bar.setProgressTintList(android.content.res.ColorStateList.valueOf(AMBER));
        bar.setProgressBackgroundTintList(android.content.res.ColorStateList.valueOf(0xFF3A3E46));
        LinearLayout.LayoutParams bLp = new LinearLayout.LayoutParams(-1, dp(8));
        bLp.topMargin = dp(8);
        sumText.addView(bar, bLp);
        sum.addView(sumText, new LinearLayout.LayoutParams(0, -2, 1f));
        list.addView(sum, rowLp());

        TextView note = text(L.t("As conquistas ficam com os saves do jogo (SteamCloud) e vão junto na pasta externa."), 12, TEXT_DIM, false);
        note.setPadding(dp(4), dp(8), dp(4), dp(4));
        list.addView(note);

        // Desbloqueadas primeiro (mais recentes no alto), depois as bloqueadas na ordem do jogo.
        Integer[] order = new Integer[total];
        for (int i = 0; i < total; i++) order[i] = i;
        java.util.Arrays.sort(order, (a, b) -> {
            Long ta = got.get(Achievements.api(a)), tb = got.get(Achievements.api(b));
            if (ta != null && tb != null) return Long.compare(tb, ta);
            if (ta != null) return -1;
            if (tb != null) return 1;
            return Integer.compare(a, b);
        });
        for (int i : order) list.addView(row(i, got.get(Achievements.api(i))), rowLp());

        ScrollView scroll = new ScrollView(this);
        scroll.addView(list);
        root.addView(scroll, new LinearLayout.LayoutParams(-1, 0, 1f));
        root.setOnApplyWindowInsetsListener((v, insets) -> {
            if (Build.VERSION.SDK_INT >= 30) {
                android.graphics.Insets b = insets.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
                v.setPadding(b.left, b.top, b.right, b.bottom);
            }
            return insets;
        });
        setContentView(root);
    }

    private LinearLayout row(int i, Long when) {
        boolean on = when != null;
        LinearLayout c = box();
        c.setOrientation(LinearLayout.HORIZONTAL);
        c.setGravity(Gravity.CENTER_VERTICAL);
        ImageView icon = new ImageView(this);
        icon.setImageResource(R.drawable.ic_trophy);
        if (!on) {
            ColorMatrix gray = new ColorMatrix();
            gray.setSaturation(0f);
            icon.setColorFilter(new ColorMatrixColorFilter(gray));
            icon.setImageAlpha(90);
        }
        c.addView(icon, new LinearLayout.LayoutParams(dp(40), dp(40)));
        LinearLayout t = new LinearLayout(this);
        t.setOrientation(LinearLayout.VERTICAL);
        t.setPadding(dp(14), 0, 0, 0);
        t.addView(text(Achievements.title(i), 15, on ? TEXT : TEXT_DIM, true));
        TextView d = text(Achievements.desc(i), 12, on ? TEXT_DIM : 0xFF6B7078, false);
        d.setPadding(0, dp(2), 0, 0);
        t.addView(d);
        TextView s = text(on ? String.format(L.t("Desbloqueada em %s"), Achievements.formatDate(when)) : L.t("Bloqueada"),
                11, on ? AMBER : 0xFF6B7078, on);
        s.setPadding(0, dp(4), 0, 0);
        t.addView(s);
        c.addView(t, new LinearLayout.LayoutParams(0, -2, 1f));
        return c;
    }

    private LinearLayout box() {
        LinearLayout c = new LinearLayout(this);
        c.setPadding(dp(14), dp(12), dp(14), dp(12));
        GradientDrawable bg = new GradientDrawable();
        bg.setColor(SURFACE);
        bg.setCornerRadius(dp(14));
        bg.setStroke(dp(1), STROKE);
        c.setBackground(bg);
        return c;
    }

    private LinearLayout.LayoutParams rowLp() {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1, -2);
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
        return (int) TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v, getResources().getDisplayMetrics());
    }
}
