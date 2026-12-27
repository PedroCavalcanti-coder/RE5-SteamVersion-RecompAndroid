package com.re5.recompiled;

import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.util.Arrays;

/**
 * Regras das pastas escolhidas pelo jogador (jogo e saves), sem classes do Android: GameFoldersTest.
 *
 * O save do jogo (SteamCloud/21690/savedata.bin) só abre na conta que o gravou. Os 8 primeiros bytes são o SteamID64 dela
 * em XOR com uma chave fixa (conferido em saves de dois ids conhecidos, 419412 e 737742). Lendo o id do próprio save, o app
 * abre o jogo com ele em vez de alterar o arquivo.
 */
final class GameFolders {
    static final String DATA = "nativePC_MT", SAVE = "savedata.bin", CLOUD = "SteamCloud/21690", GAME_CLOUD = "user/drive_c/Users/Player/" + CLOUD;
    private static final long SAVE_KEY = 0x00004BC008112100L, STEAM_BASE = 0x0110000100000000L;

    private GameFolders() {}

    /** Pasta que tem os dados do jogo, a partir da escolhida: ela mesma, a de cima (escolheu nativePC_MT) ou uma dentro. null = nenhuma. */
    static File find(File picked) {
        if (picked == null) return null;
        if (new File(picked, DATA).isDirectory()) return picked;
        if (picked.getName().equalsIgnoreCase(DATA) && picked.isDirectory()) return picked.getParentFile();
        if (new File(picked, "game/" + DATA).isDirectory()) return new File(picked, "game");
        File[] kids = picked.listFiles(File::isDirectory);
        if (kids == null) return null;
        Arrays.sort(kids);
        for (File k : kids) if (new File(k, DATA).isDirectory()) return k;
        return null;
    }

    /** Onde o jogo fica nessa escolha: a pasta que já o tem, ou "game" dentro dela (o game.rar tem tudo em game/). */
    static File target(File picked) {
        File f = find(picked);
        return f != null ? f : picked.getName().equals("game") ? picked : new File(picked, "game");
    }

    /** Conta (32 bits) gravada no save; 0 = não é um save com id que dê para ler. */
    static long saveAccount(File save) {
        byte[] b = new byte[8];
        try (FileInputStream in = new FileInputStream(save)) {
            int n = 0, r;
            while (n < 8 && (r = in.read(b, n, 8 - n)) > 0) n += r;
            if (n < 8) return 0;
        } catch (IOException e) {
            return 0;
        }
        long v = 0;
        for (int i = 7; i >= 0; i--) v = v << 8 | (b[i] & 0xFF);
        v ^= SAVE_KEY;
        return (v & 0xFFFFFFFF00000000L) == STEAM_BASE ? v & 0xFFFFFFFFL : 0;
    }

    static File gameSave(File gameDir) { return new File(gameDir, GAME_CLOUD + "/" + SAVE); }

    static File folderSave(File saveDir) { return new File(saveDir, CLOUD + "/" + SAVE); }

    /** Quem escolhe a pasta do save pode apontar para dentro dela (21690, SteamCloud): sobe até a que contém SteamCloud. */
    static File saveRoot(File picked) {
        if (folderSave(picked).isFile()) return picked;
        if (picked.getName().equals("21690") && picked.getParentFile() != null && picked.getParentFile().getName().equals("SteamCloud"))
            return picked.getParentFile().getParentFile();
        if (picked.getName().equals("SteamCloud") && new File(picked, "21690").isDirectory()) return picked.getParentFile();
        return picked;
    }

    /** savedata.bin solto na pasta (copiado à mão): vai uma cópia para o lugar que o app usa. O original fica. */
    static boolean adoptLoose(File saveDir) throws IOException {
        if (folderSave(saveDir).isFile()) return false;
        for (String s : new String[]{SAVE, "21690/" + SAVE, "remote/" + SAVE, "21690/remote/" + SAVE}) {
            File f = new File(saveDir, s);
            if (!f.isFile()) continue;
            copy(f, folderSave(saveDir));
            return true;
        }
        return false;
    }

    /** Os dois lados têm save e são diferentes: a data não diz qual vale (um jogo recém-aberto grava um save vazio e novo). */
    static boolean conflict(File gameDir, File saveDir) {
        File a = gameSave(gameDir), b = folderSave(saveDir);
        if (!a.isFile() || !b.isFile()) return false;
        try {
            return !Arrays.equals(Files.readAllBytes(a.toPath()), Files.readAllBytes(b.toPath()));
        } catch (IOException e) {
            return true;
        }
    }

    /** O jogador escolheu qual save vale. O outro lado é guardado em save_backup/troca_N (na pasta do jogo) antes de ser trocado. */
    static void use(File gameDir, File saveDir, boolean fromFolder) throws IOException {
        File game = new File(gameDir, GAME_CLOUD), folder = new File(saveDir, CLOUD);
        File from = fromFolder ? folder : game, to = fromFolder ? game : folder;
        int n = 1;
        while (new File(gameDir, "save_backup/troca_" + n).exists()) n++;
        copyTree(to, new File(gameDir, "save_backup/troca_" + n));
        copyTree(from, to);
        long now = System.currentTimeMillis();   // o escolhido passa a ser o mais novo dos dois
        for (File d : new File[]{from, to}) if (!new File(d, SAVE).setLastModified(now)) throw new IOException("data " + d);
    }

    /** Troca de pasta do jogo: leva o save da antiga quando a nova não tem nenhum. */
    static boolean carrySave(File oldDir, File newDir) throws IOException {
        if (oldDir.equals(newDir) || !gameSave(oldDir).isFile() || gameSave(newDir).isFile()) return false;
        copyTree(new File(oldDir, GAME_CLOUD), new File(newDir, GAME_CLOUD));
        return true;
    }

    static void copyTree(File from, File to) throws IOException {
        if (from.isFile()) { copy(from, to); return; }
        File[] kids = from.listFiles();
        if (kids != null) for (File k : kids) copyTree(k, new File(to, k.getName()));
    }

    private static void copy(File from, File to) throws IOException {
        Files.createDirectories(to.getParentFile().toPath());
        File tmp = new File(to.getPath() + ".re5tmp");
        Files.copy(from.toPath(), tmp.toPath(), StandardCopyOption.REPLACE_EXISTING);
        Files.move(tmp.toPath(), to.toPath(), StandardCopyOption.REPLACE_EXISTING);
        if (!to.setLastModified(from.lastModified())) throw new IOException("data " + to);
    }
}
