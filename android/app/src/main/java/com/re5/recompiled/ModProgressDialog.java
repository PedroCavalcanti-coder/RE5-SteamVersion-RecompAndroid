package com.re5.recompiled;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.res.ColorStateList;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.util.TypedValue;
import android.view.Gravity;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;

/**
 * Janela com barra de progresso para o que mexe nos arquivos do jogo (adicionar mod, ligar/desligar mod).
 * Não fecha sozinha nem ao tocar fora: só quando o trabalho termina. Pode ser chamada de qualquer thread.
 */
final class ModProgressDialog {
    private static final int RED = 0xFFC8102E, SURFACE = 0xFF15171B, TEXT = 0xFFF1F1F1, TEXT_DIM = 0xFF9BA1A8;

    private final Activity act;
    private AlertDialog dialog;
    private TextView title, percent, detail;
    private ProgressBar bar;

    ModProgressDialog(Activity act, String titleText) {
        this.act = act;
        act.runOnUiThread(() -> {
            LinearLayout box = new LinearLayout(act);
            box.setOrientation(LinearLayout.VERTICAL);
            int p = dp(20);
            box.setPadding(p, p, p, p);
            GradientDrawable bg = new GradientDrawable();
            bg.setColor(SURFACE);
            bg.setCornerRadius(dp(16));
            box.setBackground(bg);
            title = text(titleText, 16, TEXT, true);
            box.addView(title);
            percent = text("0%", 28, TEXT, true);
            percent.setPadding(0, dp(8), 0, 0);
            box.addView(percent);
            bar = new ProgressBar(act, null, android.R.attr.progressBarStyleHorizontal);
            bar.setMax(1000);
            bar.setProgressTintList(ColorStateList.valueOf(RED));
            bar.setProgressBackgroundTintList(ColorStateList.valueOf(0xFF3A3E46));
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1, dp(8));
            lp.setMargins(0, dp(10), 0, dp(8));
            box.addView(bar, lp);
            detail = text("", 12, TEXT_DIM, false);
            detail.setMaxLines(3);
            box.addView(detail);
            dialog = new AlertDialog.Builder(act, android.R.style.Theme_DeviceDefault_Dialog_Alert).setView(box).setCancelable(false).create();
            dialog.setCanceledOnTouchOutside(false);
            if (!act.isFinishing()) dialog.show();
        });
    }

    void update(String titleText, int permille, String file) {
        act.runOnUiThread(() -> {
            if (dialog == null) return;
            if (titleText != null) title.setText(titleText);
            int pm = Math.max(0, Math.min(1000, permille));
            bar.setProgress(pm);
            percent.setText(String.format(java.util.Locale.US, "%.1f%%", pm / 10f));
            if (file != null) detail.setText(file);
        });
    }

    /** Sem porcentagem: para conferências cuja duração não se sabe (barra girando, sem "0%"). */
    void indeterminate() {
        act.runOnUiThread(() -> {
            if (dialog == null) return;
            bar.setIndeterminate(true);
            percent.setText("");
        });
    }

    void dismiss() {
        act.runOnUiThread(() -> {
            try {
                if (dialog != null && dialog.isShowing()) dialog.dismiss();
            } catch (RuntimeException ignored) {}
            dialog = null;
        });
    }

    private TextView text(String s, int sp, int color, boolean bold) {
        TextView t = new TextView(act);
        t.setText(s);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp);
        t.setTextColor(color);
        t.setTypeface(Typeface.create(bold ? "sans-serif-medium" : "sans-serif", bold ? Typeface.BOLD : Typeface.NORMAL));
        t.setGravity(Gravity.START);
        return t;
    }

    private int dp(float v) {
        return Math.round(TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v, act.getResources().getDisplayMetrics()));
    }
}
