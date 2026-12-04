import com.re5.recompiled.ExtractProgress;

import java.util.HashMap;
import java.util.Locale;
import java.util.Map;

/**
 * Teste do cálculo de progresso da extração (android/.../ExtractProgress.java, sem Android).
 * Compilado e executado por tests/python/test_extract_progress.py. Sai com código 1 na primeira falha.
 */
public class ExtractProgressTest {
    static int checks = 0;

    static void eq(Object want, Object got, String what) {
        checks++;
        if (!java.util.Objects.equals(want, got)) {
            System.out.println("FALHOU: " + what + " esperado=" + want + " obtido=" + got);
            System.exit(1);
        }
    }

    static void ok(boolean c, String what) {
        eq(true, c, what);
    }

    /** "Disco" falso: nome -> tamanho atual; ausente = -1. */
    static final class Disk implements ExtractProgress.Probe {
        final Map<String, Long> files = new HashMap<>();
        public long length(String name) {
            Long l = files.get(name);
            return l == null ? -1 : l;
        }
    }

    static final long MB = 1L << 20, GB = 1L << 30;

    static void permille() {
        eq(-1, ExtractProgress.permille(0, 0), "total 0 = desconhecido");
        eq(-1, ExtractProgress.permille(5, -1), "total negativo");
        eq(0, ExtractProgress.permille(0, 100), "0%");
        eq(500, ExtractProgress.permille(50, 100), "50%");
        eq(999, ExtractProgress.permille(100, 100), "100% só ao terminar: segura em 999");
        eq(999, ExtractProgress.permille(200, 100), "passou do total");
        long total = (long) (14.5 * GB);
        eq(82, ExtractProgress.permille((long) (1.2 * GB), total), "1,2 de 14,5 GB = 8,2%");
    }

    /** O caso do bug: um arquivo único enorme cresce no disco; a barra tem que andar durante ele. */
    static void singleHugeFile() {
        Disk d = new Disk();
        long size = 10 * GB;
        ExtractProgress.Frontier f = new ExtractProgress.Frontier(new String[]{"game/big.arc"}, new long[]{size}, d);
        f.poll();
        eq(0L, f.done(), "nada feito no começo");
        int last = -1;
        for (int i = 1; i <= 10; i++) {
            d.files.put("game/big.arc", size * i / 10);
            f.poll();
            int pm = ExtractProgress.permille(f.done(), f.total());
            ok(pm > last, "a barra anda durante o arquivo único (" + pm + " > " + last + ")");
            last = pm;
        }
        eq(size, f.done(), "arquivo completo conta inteiro");
        eq(1, f.completedFiles(), "1 arquivo completo");
        eq(null, f.currentName(), "sem arquivo em andamento no fim");
    }

    static void fewFilesInOrder() {
        Disk d = new Disk();
        String[] n = {"a", "b", "c", "d"};
        long[] sz = {100, 0, 300, 50};
        ExtractProgress.Frontier f = new ExtractProgress.Frontier(n, sz, d);
        eq(450L, f.total(), "total");
        long prev = 0;
        // a cresce
        for (long len : new long[]{10, 60, 99}) {
            d.files.put("a", len);
            f.poll();
            ok(f.done() >= prev, "monótono");
            prev = f.done();
            eq("a", f.currentName(), "atual = a");
        }
        eq(99L, f.done(), "a em 99/100 (nunca completo antes da hora)");
        d.files.put("a", 100L);
        d.files.put("b", 0L);          // arquivo vazio criado: completo
        d.files.put("c", 150L);
        f.poll();
        eq("c", f.currentName(), "a e b prontos, c em andamento");
        eq(250L, f.done(), "100 + 0 + 150");
        eq(2, f.completedFiles(), "a e b");
        d.files.put("c", 300L);
        d.files.put("d", 50L);
        f.poll();
        eq(450L, f.done(), "tudo");
        eq(4, f.completedFiles(), "4 arquivos");
    }

    static void resumeCountsWhatIsAlreadyThere() {
        Disk d = new Disk();
        d.files.put("a", 100L);   // completo de uma tentativa anterior
        d.files.put("c", 300L);   // idem
        ExtractProgress.Frontier f = new ExtractProgress.Frontier(new String[]{"a", "b", "c"}, new long[]{100, 200, 300}, d);
        f.poll();
        eq(400L, f.done(), "já feitos contam desde o começo (retomada não volta a 0%)");
        eq(2, f.completedFiles(), "2 completos");
        eq("b", f.currentName(), "só falta b");
        d.files.put("b", 120L);
        f.poll();
        eq(520L, f.done(), "400 + 120");
        d.files.put("b", 200L);
        f.poll();
        eq(600L, f.done(), "tudo");
    }

    static void skippedEntryDoesNotStallTheBar() {
        Disk d = new Disk();
        // "link" tem tamanho na listagem mas o unrar nunca cria o arquivo
        ExtractProgress.Frontier f = new ExtractProgress.Frontier(new String[]{"link", "x", "y"}, new long[]{10, 100, 100}, d);
        d.files.put("x", 40L);   // x já existe: link terminou/foi pulado
        f.poll();
        eq("x", f.currentName(), "passou do que nunca aparece");
        eq(10L + 40L, f.done(), "link contado + parcial de x");
    }

    static void staleLaterPartialIsIgnored() {
        Disk d = new Disk();
        d.files.put("y", 30L);    // sobra incompleta que não deu para apagar
        ExtractProgress.Frontier f = new ExtractProgress.Frontier(new String[]{"x", "y"}, new long[]{100, 100}, d);
        d.files.put("x", 20L);
        f.poll();
        eq("x", f.currentName(), "a sobra de y não prova que x acabou");
        eq(20L, f.done(), "só o parcial de x");
    }

    static void rate() {
        ExtractProgress.Rate r = new ExtractProgress.Rate();
        long total = 10 * GB, speed = 50 * MB;
        ExtractProgress.Snap s = null;
        long t0 = 1_000_000, done = 0;
        s = r.update(t0, 0, total);
        eq(0.0, s.bytesPerSec, "sem medida no primeiro ponto");
        eq(-1L, s.etaSec, "sem ETA ainda");
        for (int i = 1; i <= 40; i++) {                 // 20 s a 50 MB/s, amostra a cada 500 ms
            done += speed / 2;
            s = r.update(t0 + i * 500L, done, total);
        }
        ok(Math.abs(s.bytesPerSec - speed) / speed < 0.02, "velocidade ~50 MB/s: " + s.bytesPerSec);
        long wantEta = (long) Math.ceil((total - done) / (double) speed);
        ok(Math.abs(s.etaSec - wantEta) <= 3, "ETA ~" + wantEta + " obtido " + s.etaSec);
        eq(ExtractProgress.permille(done, total), s.permille, "permille coerente");

        // a velocidade cai pela metade: o número converge sem pular de uma vez
        double before = s.bytesPerSec;
        done += speed / 4;
        s = r.update(t0 + 41 * 500L, done, total);
        ok(s.bytesPerSec < before && s.bytesPerSec > before * 0.8, "suaviza a queda: " + before + " -> " + s.bytesPerSec);

        // a barra nunca anda para trás nem passa do total
        long prev = s.done;
        s = r.update(t0 + 42 * 500L, prev - 1000, total);
        eq(prev, s.done, "done não recua");
        s = r.update(t0 + 43 * 500L, total * 2, total);
        eq(total, s.done, "done não passa do total");
        eq(999, s.permille, "999 até terminar");

        r.reset();
        s = r.update(t0 + 100_000, 0, 1000);
        eq(0.0, s.bytesPerSec, "reset zera a velocidade");
    }

    static void throttle() {
        ExtractProgress.Throttle t = new ExtractProgress.Throttle(300);
        ok(t.ready(0), "primeira passa");
        ok(!t.ready(100), "100 ms depois não");
        ok(!t.ready(299), "299 ms depois não");
        ok(t.ready(300), "300 ms depois sim");
        ok(!t.ready(350), "de novo segura");
    }

    static void text() {
        Locale pt = new Locale("pt", "BR");
        eq("12,3%", ExtractProgress.percent(123, pt), "percentual pt-BR");
        eq("0,0%", ExtractProgress.percent(0, pt), "zero");
        eq("12.3%", ExtractProgress.percent(123, Locale.US), "percentual en");
        eq("…", ExtractProgress.percent(-1, pt), "desconhecido");
        eq("1,2 / 14,5 GB", ExtractProgress.sizes((long) (1.2 * GB), (long) (14.5 * GB), pt), "exemplo do pedido");
        eq("300 / 900 MB", ExtractProgress.sizes(300 * MB, 900 * MB, pt), "em MB");
        eq("1,5 GB", ExtractProgress.size((long) (1.5 * GB), pt), "tamanho");
        eq("45 MB/s", ExtractProgress.speed(45.2 * MB, pt), "velocidade alta sem casa");
        eq("4,5 MB/s", ExtractProgress.speed(4.5 * MB, pt), "velocidade média");
        eq("512 KB/s", ExtractProgress.speed(512 * 1024.0, pt), "velocidade baixa");
        eq("", ExtractProgress.speed(0, pt), "sem velocidade");
        eq("35 s", ExtractProgress.eta(35), "ETA em s");
        eq("4 min 20 s", ExtractProgress.eta(260), "ETA em min");
        eq("1 h 05 min", ExtractProgress.eta(3900), "ETA em h");
        eq("", ExtractProgress.eta(-1), "ETA desconhecido");
        eq("pasta/arquivo.arc", ExtractProgress.shortName("game/nativePC_MT/pasta/arquivo.arc"), "nome curto");
        eq("arquivo.arc", ExtractProgress.shortName("arquivo.arc"), "nome sem pasta");
        eq("", ExtractProgress.shortName(null), "nome nulo");
    }

    static void summaryLine() {
        Locale pt = new Locale("pt", "BR");
        ExtractProgress.Rate r = new ExtractProgress.Rate();
        long total = (long) (14.5 * GB);
        r.update(0, 0, total);
        ExtractProgress.Snap s = null;
        long done = 0;
        for (int i = 1; i <= 6; i++) {
            done += 100 * MB;
            s = r.update(i * 1000L, done, total);
        }
        String line = ExtractProgress.summary(s, pt, "restantes");
        ok(line.startsWith("4,0% · 0,6 / 14,5 GB · 100 MB/s · "), "linha da notificação: " + line);
        ok(line.endsWith(" restantes"), "termina com 'restantes': " + line);
        eq("", ExtractProgress.summary(ExtractProgress.Snap.NONE, pt, "restantes"), "sem dados, sem texto");
    }

    public static void main(String[] a) {
        permille();
        singleHugeFile();
        fewFilesInOrder();
        resumeCountsWhatIsAlreadyThere();
        skippedEntryDoesNotStallTheBar();
        staleLaterPartialIsIgnored();
        rate();
        throttle();
        text();
        summaryLine();
        System.out.println("OK " + checks + " verificações");
    }
}
