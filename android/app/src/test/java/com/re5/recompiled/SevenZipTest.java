package com.re5.recompiled;

import static org.junit.Assert.*;

import org.apache.commons.compress.archivers.sevenz.SevenZArchiveEntry;
import org.apache.commons.compress.archivers.sevenz.SevenZOutputFile;
import org.junit.Assume;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

import java.io.File;
import java.nio.file.Files;
import java.util.Random;

public class SevenZipTest {
    @Rule public TemporaryFolder tmp = new TemporaryFolder();

    private static byte[] data(int n, long seed) { byte[] b = new byte[n]; new Random(seed).nextBytes(b); return b; }

    private static void add(SevenZOutputFile z, String name, byte[] b) throws Exception {
        SevenZArchiveEntry e = new SevenZArchiveEntry();
        e.setName(name);
        e.setSize(b.length);
        z.putArchiveEntry(e);
        z.write(b);
        z.closeArchiveEntry();
    }

    @Test public void extrai_retoma_e_nao_sai_da_pasta() throws Exception {
        File a = tmp.newFile("jogo.7z"), out = tmp.newFolder("a", "game");
        byte[] big = data(3 << 20, 1), small = data(500, 2);
        try (SevenZOutputFile z = new SevenZOutputFile(a)) {
            add(z, "game/nativePC_MT/Image/x.arc", big);
            add(z, "game/nativePC_MT/system/shader.arc", small);
            add(z, "../../fora.txt", small);
        }
        long[] last = new long[2];
        SevenZip.Result r = SevenZip.extract(a, out, 0, (n, f, d, t) -> { last[0] = d; last[1] = t; return true; });
        assertEquals(2, r.files);
        assertEquals(last[1], last[0]);
        assertArrayEquals(big, Files.readAllBytes(new File(out, "game/nativePC_MT/Image/x.arc").toPath()));
        assertArrayEquals(small, Files.readAllBytes(new File(out, "game/nativePC_MT/system/shader.arc").toPath()));
        assertFalse(new File(tmp.getRoot(), "fora.txt").exists());
        assertEquals(small.length, SevenZip.extract(a, out, 0, (n, f, d, t) -> true).bytes);   // o grande já estava lá
    }

    @Test public void cancelar_nao_deixa_arquivo_pela_metade() throws Exception {
        File a = tmp.newFile("c.7z"), out = tmp.newFolder("c");
        try (SevenZOutputFile z = new SevenZOutputFile(a)) { add(z, "nativePC_MT/x.arc", data(12 << 20, 3)); }
        assertTrue(SevenZip.extract(a, out, 0, (n, f, d, t) -> d < (4 << 20)).cancelled);
        assertEquals(0, new File(out, "nativePC_MT").list().length);
    }

    @Test public void sem_espaco_avisa_antes() throws Exception {
        File a = tmp.newFile("e.7z");
        try (SevenZOutputFile z = new SevenZOutputFile(a)) { add(z, "nativePC_MT/x.arc", data(100, 4)); }
        try {
            SevenZip.extract(a, tmp.newFolder("e"), Long.MAX_VALUE / 2, (n, f, d, t) -> true);
            fail();
        } catch (SevenZip.NoSpace x) { assertTrue(x.need > 100); }
    }

    @Test public void so_executavel_fora_dos_dados_pode_ser_pulado() {
        assertTrue(SevenZip.optional("game/re5dx9.exe"));
        assertTrue(SevenZip.optional("steam_api.DLL"));
        assertFalse(SevenZip.optional("game/nativePC_MT/system/shader.arc"));
        assertFalse(SevenZip.optional("nativePC_MT/coisa.dll"));
        assertTrue(SevenZip.isSevenZip(new byte[]{'7', 'z', (byte) 0xBC, (byte) 0xAF}, 4));
        assertFalse(SevenZip.isSevenZip(new byte[]{'R', 'a', 'r', '!'}, 4));
    }

    /** .7z feito por outro programa (o tar do Windows, libarchive). */
    @Test public void le_7z_de_outro_programa() throws Exception {
        File tar = new File("C:/Windows/System32/tar.exe");
        Assume.assumeTrue(tar.isFile());
        File src = tmp.newFolder("src"), d = new File(src, "Jogo é/nativePC_MT/etc"), out = tmp.newFolder("o");
        assertTrue(d.mkdirs());
        byte[] b = data(2 << 20, 5);
        Files.write(new File(d, "x.arc").toPath(), b);
        File a = new File(tmp.getRoot(), "win.7z");
        Process p = new ProcessBuilder(tar.getPath(), "-a", "-c", "-f", a.getPath(), "-C", src.getPath(), "Jogo é").inheritIO().start();
        assertEquals(0, p.waitFor());
        SevenZip.Result r = SevenZip.extract(a, out, 0, (n, f, dd, t) -> true);
        assertEquals(1, r.files);
        File[] top = out.listFiles();
        assertEquals(1, top.length);
        assertArrayEquals(b, Files.readAllBytes(new File(top[0], "nativePC_MT/etc/x.arc").toPath()));
    }
}
