package com.re5.recompiled;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;

/** A conferência dos dados do jogo depois da extração (GameCheck), sem o executável. */
public class GameCheckTest {
    @Rule
    public TemporaryFolder tmp = new TemporaryFolder();

    private static void touch(File f) throws IOException {
        f.getParentFile().mkdirs();
        try (FileOutputStream o = new FileOutputStream(f)) {
            o.write(1);
        }
    }

    /** nativePC_MT como o da Steam, com {@code arcs} arquivos em Image/Archive. */
    private static void fakeData(File data, int arcs) throws IOException {
        for (String d : GameCheck.REQUIRED_DIRS) new File(data, d).mkdirs();
        touch(new File(data, "system/shader.arc"));
        touch(new File(data, "sound/se/x.xsb"));
        for (int i = 0; i < arcs; i++) touch(new File(data, "Image/Archive/a" + i + ".arc"));
    }

    @Test
    public void jogoCompletoSemExecutavelPassa() throws IOException {
        File game = tmp.newFolder("game");
        fakeData(new File(game, "nativePC_MT"), 1152);
        assertNull(GameCheck.messageOrNull(game));
        assertTrue(GameCheck.check(game).ok());
    }

    @Test
    public void semNativePcMtDizIssoEMostraOConteudo() throws IOException {
        File game = tmp.newFolder("game");
        touch(new File(game, "re5dx9.exe"));
        String m = GameCheck.messageOrNull(game);
        assertNotNull(m);
        assertTrue(m, m.contains("nativePC_MT"));
        assertTrue(m, m.contains("re5dx9.exe"));
        assertFalse(GameCheck.check(game).hasData);
    }

    @Test
    public void faltandoPastasListaCadaUma() throws IOException {
        File game = tmp.newFolder("game");
        File data = new File(game, "nativePC_MT");
        fakeData(data, 1152);
        GameStorage.deleteTree(new File(data, "sound"));
        GameStorage.deleteTree(new File(data, "system"));
        GameCheck.Result r = GameCheck.check(game);
        assertTrue(r.missing.contains("nativePC_MT/sound/"));
        assertTrue(r.missing.contains("nativePC_MT/system/"));
        assertTrue(r.missing.contains("nativePC_MT/system/shader.arc"));
        String m = GameCheck.messageOrNull(game);
        assertTrue(m, m.contains("nativePC_MT/sound/"));
    }

    @Test
    public void poucosArcsEhDownloadIncompleto() throws IOException {
        File game = tmp.newFolder("game");
        fakeData(new File(game, "nativePC_MT"), 300);
        String m = GameCheck.messageOrNull(game);
        assertNotNull(m);
        assertTrue(m, m.contains("300"));
        assertTrue(m, m.contains("1152"));
    }

    @Test
    public void maiusculasDiferentesValem() throws IOException {
        File game = tmp.newFolder("game");
        File data = new File(game, "NATIVEPC_MT");
        fakeData(data, 1152);
        new File(data, "sound").renameTo(new File(data, "Sound"));
        assertNull(GameCheck.messageOrNull(game));
    }

    @Test
    public void pastaAMaisPorForaSobe() throws IOException {
        File game = tmp.newFolder("game");
        File outer = new File(game, "Resident Evil 5/RE5");
        fakeData(new File(outer, "nativePC_MT"), 1152);
        touch(new File(outer, "re5dx9.exe"));
        assertNotNull(GameCheck.normalize(game));
        assertTrue(new File(game, "nativePC_MT/system/shader.arc").isFile());
        assertTrue(new File(game, "re5dx9.exe").isFile());
        assertFalse(new File(game, "Resident Evil 5").exists());
        assertNull(GameCheck.messageOrNull(game));
    }

    @Test
    public void conteudoSemAPastaNativePcMtGanhaAPasta() throws IOException {
        File game = tmp.newFolder("game");
        fakeData(game, 1152);                       // Image/, sound/, system/... direto na pasta do jogo
        touch(new File(game, "re5dx9.clean.exe"));
        assertNotNull(GameCheck.normalize(game));
        assertTrue(new File(game, "nativePC_MT/Image/Archive/a0.arc").isFile());
        assertTrue(new File(game, "re5dx9.clean.exe").isFile());   // arquivos soltos ficam onde estão
        assertNull(GameCheck.messageOrNull(game));
    }

    @Test
    public void pastaJaCertaNaoMexe() throws IOException {
        File game = tmp.newFolder("game");
        fakeData(new File(game, "nativePC_MT"), 1152);
        fakeData(new File(game, "mods/x/nativePC_MT"), 0);
        assertNull(GameCheck.normalize(game));
        assertTrue(new File(game, "mods/x/nativePC_MT").isDirectory());
    }

    @Test
    public void pacoteDoCodigoNaoEhConfundidoComOJogo() throws IOException {
        File game = tmp.newFolder("game");
        touch(new File(game, "re5pack/manifest.json"));
        assertNull(GameCheck.normalize(game));
        assertEquals(1, game.list().length);
    }
}
