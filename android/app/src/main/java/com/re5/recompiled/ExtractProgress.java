package com.re5.recompiled;

import java.util.ArrayDeque;
import java.util.Locale;

/**
 * Cálculo do progresso da extração, sem nada do Android (testado em tests/python/test_extract_progress.py).
 *
 * Por que isto existe: o unrar escreve "Extracting  nome(56 colunas)\b\b\b\b  NN%...\b\b\b\bOK" tudo na MESMA
 * linha, então o launcher só via o nome (sujo de backspaces) quando o arquivo inteiro acabava, nunca achava o
 * tamanho dele e o progresso ficava em 0. Aqui o progresso vem do disco: o unrar extrai na ordem da listagem
 * ({@code unrar lt}), então os bytes feitos = arquivos completos + o tamanho atual do arquivo em andamento.
 * Isso funciona mesmo com um único arquivo enorme e não depende do formato de texto do unrar.
 */
public final class ExtractProgress {
    private ExtractProgress() {}

    /** Tamanho atual do arquivo no disco; -1 se ainda não existe. */
    public interface Probe {
        long length(String name);
    }

    /** Retrato do progresso: o que a tela e a notificação mostram. Imutável. */
    public static final class Snap {
        public static final Snap NONE = new Snap(-1, -1, -1, 0, -1);
        public final long done, total;
        /** 0..999 enquanto roda (1000 só no fim); -1 = desconhecido (barra indeterminada). */
        public final int permille;
        /** Bytes por segundo, suavizado; 0 = ainda sem medida. */
        public final double bytesPerSec;
        /** Segundos restantes; -1 = ainda sem estimativa. */
        public final long etaSec;

        Snap(long done, long total, int permille, double bytesPerSec, long etaSec) {
            this.done = done;
            this.total = total;
            this.permille = permille;
            this.bytesPerSec = bytesPerSec;
            this.etaSec = etaSec;
        }

        public boolean determinate() {
            return permille >= 0;
        }
    }

    /** Fração em milésimos; 0..999 (o 1000 só é anunciado ao terminar). -1 se o total é desconhecido. */
    public static int permille(long done, long total) {
        if (total <= 0 || done < 0) return -1;
        long p = done * 1000 / total;   // done e total < 2^53: não estoura mesmo com dezenas de GB
        return (int) Math.max(0, Math.min(999, p));
    }

    // ------------------------------------------------------------------ progresso medido no disco

    /**
     * Acompanha a extração de uma lista de arquivos (na ordem do arquivo compactado) olhando o disco.
     * O arquivo em andamento é o primeiro ainda não completo; um posterior já existente prova que os
     * anteriores acabaram (ou foram pulados), então um arquivo que o unrar nunca cria não trava a barra.
     */
    public static final class Frontier {
        private static final int LOOKAHEAD = 4;
        private final String[] names;
        private final long[] sizes;
        private final boolean[] already;      // completo antes de começar (retomada)
        private final boolean[] stale;        // existia pela metade antes de começar: não prova nada
        private final Probe probe;
        private final long total;
        private long base;                    // bytes dos que já estavam completos
        private long finished;                // bytes dos que a extração terminou
        private int finishedCount, idx;
        private long partial;

        public Frontier(String[] names, long[] sizes, Probe probe) {
            this.names = names;
            this.sizes = sizes;
            this.probe = probe;
            int n = names.length;
            already = new boolean[n];
            stale = new boolean[n];
            long t = 0;
            for (int i = 0; i < n; i++) {
                t += sizes[i];
                long len = probe.length(names[i]);
                if (len == sizes[i]) {
                    already[i] = true;
                    base += sizes[i];
                    finishedCount++;
                } else if (len >= 0) {
                    stale[i] = true;
                }
            }
            total = t;
        }

        public long total() {
            return total;
        }

        /** Relê o disco (barato: o arquivo atual e até {@value #LOOKAHEAD} seguintes). */
        public void poll() {
            int n = names.length;
            for (;;) {
                while (idx < n && already[idx]) idx++;
                if (idx >= n) {
                    partial = 0;
                    return;
                }
                long len = probe.length(names[idx]);
                if (len >= 0 && len >= sizes[idx]) {   // completo (>= cobre um arquivo que cresceu além do esperado)
                    finish(idx);
                    continue;
                }
                // um posterior já criado => o atual terminou (ou o unrar o pulou)
                boolean later = false;
                for (int j = idx + 1, seen = 0; j < n && seen < LOOKAHEAD; j++) {
                    if (already[j]) continue;
                    seen++;
                    if (!stale[j] && probe.length(names[j]) >= 0) {
                        later = true;
                        break;
                    }
                }
                if (later) {
                    finish(idx);
                    continue;
                }
                partial = Math.max(0, Math.min(len, sizes[idx] - 1));   // nunca conta o arquivo como pronto antes da hora
                return;
            }
        }

        private void finish(int i) {
            finished += sizes[i];
            finishedCount++;
            already[i] = true;
            partial = 0;
        }

        /** Bytes extraídos até agora (inclui o que já existia de uma tentativa anterior). */
        public long done() {
            return base + finished + partial;
        }

        /** Quantos arquivos já estão completos. */
        public int completedFiles() {
            return finishedCount;
        }

        /** Arquivo em andamento (ou null no fim). */
        public String currentName() {
            return idx < names.length ? names[idx] : null;
        }
    }

    // ------------------------------------------------------------------ velocidade e tempo restante

    /**
     * Velocidade e ETA suavizados: a velocidade é a média da janela dos últimos {@value #WINDOW_MS} ms, depois
     * filtrada (EMA) para o número não pular a cada atualização. {@link #update} é chamado de qualquer thread.
     */
    public static final class Rate {
        static final long WINDOW_MS = 12_000;
        static final long MIN_SPAN_MS = 1_500;      // antes disso a medida é ruidosa demais
        static final double ALPHA = 0.35;
        private final ArrayDeque<long[]> samples = new ArrayDeque<>();   // {tempo, bytes}
        private double speed;
        private long maxDone;

        public synchronized void reset() {
            samples.clear();
            speed = 0;
            maxDone = 0;
        }

        /** nowMs: relógio monotônico (SystemClock.elapsedRealtime). */
        public synchronized Snap update(long nowMs, long done, long total) {
            if (done < maxDone) done = maxDone;   // a barra nunca anda para trás
            maxDone = done;
            if (total > 0 && done > total) done = total;
            samples.addLast(new long[]{nowMs, done});
            while (samples.size() > 2 && nowMs - samples.peekFirst()[0] > WINDOW_MS) samples.removeFirst();
            long[] first = samples.peekFirst();
            long span = nowMs - first[0];
            if (span >= MIN_SPAN_MS) {
                double inst = (done - first[1]) * 1000.0 / span;
                speed = speed <= 0 ? inst : speed + ALPHA * (inst - speed);
            }
            long eta = -1;
            if (total > 0 && speed > 1) eta = (long) Math.ceil(Math.max(0, total - done) / speed);
            return new Snap(done, total, permille(done, total), speed, eta);
        }
    }

    /** Deixa passar no máximo uma chamada por intervalo (callback de progresso sem custo na thread de leitura). */
    public static final class Throttle {
        private final long intervalMs;
        private long last = Long.MIN_VALUE;

        public Throttle(long intervalMs) {
            this.intervalMs = intervalMs;
        }

        public boolean ready(long nowMs) {
            if (last != Long.MIN_VALUE && nowMs - last < intervalMs) return false;
            last = nowMs;
            return true;
        }
    }

    // ------------------------------------------------------------------ texto

    /** "12,3%" (uma casa: 0,1% de 14 GB são ~14 MB, então se vê andar). */
    public static String percent(int permille, Locale loc) {
        if (permille < 0) return "…";
        return String.format(loc, "%.1f%%", Math.min(1000, permille) / 10.0);
    }

    /** "1,2 / 14,5 GB" (mesma unidade nos dois, a do total) ou, sem total, só o feito. */
    public static String sizes(long done, long total, Locale loc) {
        if (total <= 0) return size(done, loc);
        if (total >= 1L << 30) return String.format(loc, "%.1f / %.1f GB", done / (double) (1L << 30), total / (double) (1L << 30));
        if (total >= 1L << 20) return String.format(loc, "%.0f / %.0f MB", done / (double) (1L << 20), total / (double) (1L << 20));
        return String.format(loc, "%d / %d KB", done >> 10, Math.max(1, total >> 10));
    }

    public static String size(long bytes, Locale loc) {
        if (bytes >= 1L << 30) return String.format(loc, "%.1f GB", bytes / (double) (1L << 30));
        if (bytes >= 1L << 20) return String.format(loc, "%.0f MB", bytes / (double) (1L << 20));
        return String.format(loc, "%d KB", Math.max(0, bytes >> 10));
    }

    /** "45 MB/s". Vazio se ainda sem medida. */
    public static String speed(double bps, Locale loc) {
        if (bps <= 0) return "";
        if (bps >= 10 * (1 << 20)) return String.format(loc, "%.0f MB/s", bps / (1 << 20));
        if (bps >= 1 << 20) return String.format(loc, "%.1f MB/s", bps / (1 << 20));
        return String.format(loc, "%.0f KB/s", bps / 1024);
    }

    /** "1 h 05 min", "4 min 20 s", "35 s". Vazio se desconhecido. */
    public static String eta(long sec) {
        if (sec < 0) return "";
        if (sec >= 3600) return String.format(Locale.ROOT, "%d h %02d min", sec / 3600, (sec % 3600) / 60);
        if (sec >= 60) return String.format(Locale.ROOT, "%d min %02d s", sec / 60, sec % 60);
        return String.format(Locale.ROOT, "%d s", Math.max(1, sec));
    }

    /** Dois últimos trechos do caminho ("nativePC_MT/pasta/arquivo.arc" -> "pasta/arquivo.arc"). */
    public static String shortName(String name) {
        if (name == null) return "";
        String n = name.replace('\\', '/');
        int last = n.lastIndexOf('/');
        if (last <= 0) return n;
        int prev = n.lastIndexOf('/', last - 1);
        return prev < 0 ? n : n.substring(prev + 1);
    }

    /** Linha única (notificação): "12,3% · 1,8 / 14,5 GB · 45 MB/s · 4 min 20 s restantes". */
    public static String summary(Snap s, Locale loc, String remaining) {
        StringBuilder b = new StringBuilder();
        if (s.determinate()) b.append(percent(s.permille, loc));
        if (s.done >= 0) {
            if (b.length() > 0) b.append(" · ");
            b.append(sizes(s.done, s.total, loc));
        }
        String sp = speed(s.bytesPerSec, loc);
        if (!sp.isEmpty()) b.append(" · ").append(sp);
        String e = eta(s.etaSec);
        if (!e.isEmpty()) b.append(" · ").append(e).append(' ').append(remaining);
        return b.toString();
    }
}
