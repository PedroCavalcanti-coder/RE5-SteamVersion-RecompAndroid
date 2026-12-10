package com.re5.recompiled;

/**
 * Lê a saída do scripts/device_builder.py, uma linha por vez, e mantém o progresso total.
 *
 * <p>O script fala com o app por linhas que começam com {@code @@}:
 * {@code @@etapa <nome> <fração>}, {@code @@ok <caminho>} e {@code @@erro <mensagem>}. O resto é log.
 * Sem dependência do Android: testado na JVM (BuildProgressTest).
 */
public final class BuildProgress {
    /** Etapas na ordem do script, com o peso de cada uma no total (medido no PC: catálogo ~10 min,
     *  lift ~11 min, compilação a maior parte no celular). */
    static final String[] STEPS = {"conferir", "catalogo", "lift", "compilar", "ligar", "instalar", "limpar"};
    static final double[] WEIGHTS = {0.01, 0.22, 0.27, 0.44, 0.04, 0.01, 0.01};

    public String step = "";
    public double stepFraction;
    public String result;      // caminho da libre5.so, quando terminou bem
    public String error;       // mensagem do script, quando falhou de um jeito esperado
    public String lastLog = "";

    /** Processa uma linha. Devolve true se mudou o progresso ou o resultado. */
    public boolean feed(String line) {
        if (line == null) return false;
        if (!line.startsWith("@@")) {
            if (!line.trim().isEmpty()) lastLog = line.trim();
            return false;
        }
        String body = line.substring(2).trim();
        int sp = body.indexOf(' ');
        String tag = sp < 0 ? body : body.substring(0, sp);
        String rest = sp < 0 ? "" : body.substring(sp + 1).trim();
        switch (tag) {
            case "etapa": {
                String[] p = rest.split("\\s+");
                if (p.length == 0 || p[0].isEmpty()) return false;
                step = p[0];
                double f = 0;
                if (p.length > 1) {
                    try {
                        f = Double.parseDouble(p[1]);
                    } catch (NumberFormatException ignored) {
                    }
                }
                stepFraction = Math.max(0, Math.min(1, f));
                return true;
            }
            case "ok":
                result = rest;
                step = "fim";
                stepFraction = 1;
                return true;
            case "erro":
                error = rest.isEmpty() ? "erro" : rest;
                return true;
            default:
                return false;
        }
    }

    /** Progresso total em milésimos (0-1000). */
    public int permille() {
        if ("fim".equals(step)) return 1000;
        double done = 0;
        for (int i = 0; i < STEPS.length; i++) {
            if (STEPS[i].equals(step)) return (int) Math.round(1000 * (done + WEIGHTS[i] * stepFraction));
            done += WEIGHTS[i];
        }
        return 0;
    }

    /** Número da etapa (1-based) para "etapa X de N"; 0 se ainda não começou. */
    public int stepIndex() {
        for (int i = 0; i < STEPS.length; i++) if (STEPS[i].equals(step)) return i + 1;
        return "fim".equals(step) ? STEPS.length : 0;
    }
}
