package com.re5.recompiled;

import java.io.File;
import java.nio.file.Files;

/** Regras das pastas do jogador (GameFolders.java). Compilado e executado por tests/python/test_game_folders.py. */
public class GameFoldersTest {
    static int checks;

    static void eq(Object want, Object got, String what) {
        checks++;
        if (!java.util.Objects.equals(want, got)) {
            System.out.println("FALHOU: " + what + " esperado=" + want + " obtido=" + got);
            System.exit(1);
        }
    }

    static byte[] save(int account, int fill) {
        long v = (0x0110000100000000L | (account & 0xFFFFFFFFL)) ^ 0x00004BC008112100L;
        byte[] b = new byte[64];
        java.util.Arrays.fill(b, (byte) fill);
        for (int i = 0; i < 8; i++) b[i] = (byte) (v >>> (8 * i));
        return b;
    }

    static void put(File f, byte[] b, long when) throws Exception {
        f.getParentFile().mkdirs();
        Files.write(f.toPath(), b);
        f.setLastModified(when);
    }

    static int fill(File f) throws Exception { return Files.readAllBytes(f.toPath())[40]; }

    public static void main(String[] a) throws Exception {
        File root = Files.createTempDirectory("re5pastas").toFile();

        // pasta do jogo: qualquer nível razoável que a pessoa escolha
        File g = new File(root, "Meu RE5/game");
        new File(g, "nativePC_MT/Image").mkdirs();
        eq(g, GameFolders.find(g), "a própria pasta");
        eq(g, GameFolders.find(g.getParentFile()), "a de cima");
        eq(g, GameFolders.find(new File(g, "nativePC_MT")), "a de dentro");
        File other = new File(root, "x/Resident Evil 5");
        new File(other, "nativePC_MT").mkdirs();
        eq(other, GameFolders.find(new File(root, "x")), "nome qualquer dentro");
        File empty = new File(root, "vazia");
        empty.mkdirs();
        eq(null, GameFolders.find(empty), "vazia não tem jogo");
        eq(new File(empty, "game"), GameFolders.target(empty), "vazia: instala em game/ (o game.rar traz tudo em game/)");

        // id: bytes reais do começo de dois saves de ids conhecidos (sem o resto do arquivo)
        File s = new File(root, "s.bin");
        put(s, new byte[]{0x54, 0x47, 0x17, 0x08, (byte) 0xc1, 0x4b, 0x10, 0x01, 9, 9}, 1000000);
        eq(419412L, GameFolders.saveAccount(s), "id do A54");
        put(s, new byte[]{(byte) 0xce, 0x60, 0x1a, 0x08, (byte) 0xc1, 0x4b, 0x10, 0x01}, 1000000);
        eq(737742L, GameFolders.saveAccount(s), "id do PC");
        put(s, new byte[8], 1000000);
        eq(0L, GameFolders.saveAccount(s), "zeros não são um id");
        put(s, new byte[3], 1000000);
        eq(0L, GameFolders.saveAccount(s), "arquivo curto");
        eq(0L, GameFolders.saveAccount(new File(root, "nada")), "sem arquivo");
        put(s, save(0xF0000001, 0), 1000000);
        eq(0xF0000001L, GameFolders.saveAccount(s), "conta acima de 2^31 não fica negativa");

        // pasta de save: apontar para dentro, e savedata.bin solto
        File sd = new File(root, "SaveRE5");
        put(GameFolders.folderSave(sd), save(111111, 1), 2000000);
        eq(sd, GameFolders.saveRoot(new File(sd, "SteamCloud/21690")), "escolheu 21690");
        eq(sd, GameFolders.saveRoot(new File(sd, "SteamCloud")), "escolheu SteamCloud");
        eq(sd, GameFolders.saveRoot(sd), "escolheu a certa");
        File loose = new File(root, "solto");
        put(new File(loose, "savedata.bin"), save(222222, 2), 2000000);
        eq(true, GameFolders.adoptLoose(loose), "save solto aceito");
        eq(222222L, GameFolders.saveAccount(GameFolders.folderSave(loose)), "save solto copiado");
        eq(true, new File(loose, "savedata.bin").isFile(), "o original fica");

        // save vazio e NOVO no jogo contra o antigo da pasta: conflito, e a escolha não perde nenhum dos dois
        eq(false, GameFolders.conflict(g, sd), "sem save no jogo não há conflito");
        put(GameFolders.gameSave(g), save(333333, 3), 9000000);
        eq(true, GameFolders.conflict(g, sd), "saves diferentes");
        GameFolders.use(g, sd, true);
        eq(1, fill(GameFolders.gameSave(g)), "vale o da pasta, mesmo mais velho");
        eq(1, fill(GameFolders.folderSave(sd)), "a pasta não foi estragada");
        eq(3, fill(new File(g, "save_backup/troca_1/savedata.bin")), "o do jogo ficou guardado");
        eq(false, GameFolders.conflict(g, sd), "resolvido");
        put(GameFolders.gameSave(g), save(333333, 4), 9000000);
        GameFolders.use(g, sd, false);
        eq(4, fill(GameFolders.folderSave(sd)), "vale o do jogo");
        eq(1, fill(new File(g, "save_backup/troca_2/savedata.bin")), "o da pasta ficou guardado");

        // trocar a pasta do jogo leva o save, sem passar por cima de um que já esteja lá
        eq(true, GameFolders.carrySave(g, other), "leva o save");
        eq(4, fill(GameFolders.gameSave(other)), "save chegou");
        put(GameFolders.gameSave(other), save(1, 7), 1000000);
        eq(false, GameFolders.carrySave(g, other), "não sobrescreve");
        eq(7, fill(GameFolders.gameSave(other)), "intacto");

        GameFolders.copyTree(new File(root, "nao_existe"), new File(root, "y"));
        System.out.println("OK " + checks);
    }
}
