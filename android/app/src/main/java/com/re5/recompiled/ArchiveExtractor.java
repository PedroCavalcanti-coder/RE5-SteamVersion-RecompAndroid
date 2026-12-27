package com.re5.recompiled;

import android.content.Context;
import android.database.Cursor;
import android.net.Uri;
import android.provider.OpenableColumns;
import android.util.Log;

import java.io.BufferedInputStream;
import java.io.BufferedOutputStream;
import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.FilterInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.util.ArrayDeque;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * Extrai o game.rar / .zip do jogo. O tipo vem dos primeiros bytes (não do nome: o seletor do Android
 * devolve nomes como "document:1234" sem extensão), há checagem de espaço antes de começar, e os erros
 * trazem a causa (a saída do unrar). Progresso em milésimos: copiar para o cache (RAR escolhido no seletor),
 * ler o conteúdo e extrair têm cada um a sua fase.
 */
public class ArchiveExtractor {
    private static final String TAG = "ArchiveExtractor";
    private static final int BUFFER_SIZE = 64 * 1024;
    private static final long MARGIN = 200L << 20;   // folga para saves, caches e o que o sistema grava

    public interface Callback {
        void onProgress(String currentFile, long processedCount, int permille);
        void onSuccess(int totalFiles, long totalBytes);
        void onError(String error);
        /** Nova fase (título mostrado no launcher e no progresso). */
        default void onPhase(String title) {}
        /** Bytes feitos de total (total <= 0: desconhecido) na fase atual; chamado umas 3x por segundo, de qualquer thread. */
        default void onBytes(long done, long total) {}
    }

    private volatile boolean isCancelled = false;
    private Process unrarProcess = null;

    public void cancel() {
        isCancelled = true;
        if (unrarProcess != null) {
            try {
                unrarProcess.destroy();
            } catch (Exception ignored) {}
        }
    }

    private static File findExecutableUnrar(Context context) {
        // 1. Tenta carregar a partir de nativeLibraryDir (extraído pelo Android com permissão RX)
        File nativeLib = new File(context.getApplicationInfo().nativeLibraryDir, "libunrar.so");
        if (nativeLib.exists() && nativeLib.canExecute()) {
            return nativeLib;
        }

        // 2. Tenta em /data/local/tmp/unrar
        File tmpUnrar = new File("/data/local/tmp/unrar");
        if (tmpUnrar.exists() && tmpUnrar.canExecute()) {
            return tmpUnrar;
        }

        // 3. Tenta em codeCacheDir (geralmente permite execução)
        File codeCache = new File(context.getCodeCacheDir(), "unrar");
        if (extractFromAssets(context, codeCache)) {
            codeCache.setExecutable(true, false);
            return codeCache;
        }

        return nativeLib;
    }

    private static boolean extractFromAssets(Context context, File target) {
        try (InputStream in = context.getAssets().open("unrar");
             FileOutputStream out = new FileOutputStream(target)) {
            byte[] buf = new byte[BUFFER_SIZE];
            int r;
            while ((r = in.read(buf)) != -1) {
                out.write(buf, 0, r);
            }
            return true;
        } catch (Exception e) {
            Log.e(TAG, "Falha ao extrair asset unrar", e);
            return false;
        }
    }

    // ------------------------------------------------------------------ o arquivo escolhido

    private enum Kind { RAR, ZIP, SEVENZ, UNKNOWN }

    /** Nome mostrado pelo seletor (o último trecho do Uri não é o nome). */
    private static String displayName(Context c, Uri uri) {
        if (uri == null) return null;
        try (Cursor q = c.getContentResolver().query(uri, new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (q != null && q.moveToFirst() && !q.isNull(0)) return q.getString(0);
        } catch (Exception ignored) {}
        return uri.getLastPathSegment();
    }

    private static long uriSize(Context c, Uri uri) {
        if (uri == null) return -1;
        try (Cursor q = c.getContentResolver().query(uri, new String[]{OpenableColumns.SIZE}, null, null, null)) {
            if (q != null && q.moveToFirst() && !q.isNull(0)) return q.getLong(0);
        } catch (Exception ignored) {}
        return -1;
    }

    private static Kind sniff(InputStream in, String nameFallback) {
        try {
            byte[] h = new byte[4];
            int n = 0, r;
            while (n < 4 && (r = in.read(h, n, 4 - n)) > 0) n += r;
            if (n == 4 && h[0] == 'R' && h[1] == 'a' && h[2] == 'r' && h[3] == '!') return Kind.RAR;
            if (SevenZip.isSevenZip(h, n)) return Kind.SEVENZ;
            if (n >= 2 && h[0] == 'P' && h[1] == 'K') return Kind.ZIP;
        } catch (IOException ignored) {}
        String f = nameFallback == null ? "" : nameFallback.toLowerCase();
        return f.endsWith(".rar") ? Kind.RAR : f.endsWith(".zip") ? Kind.ZIP : f.endsWith(".7z") ? Kind.SEVENZ : Kind.UNKNOWN;
    }

    private static String need(long bytes) {
        return GameStorage.formatSize(bytes);
    }

    public void extractArchive(Context context, Uri archiveUri, String directFilePath, File targetDir, Callback callback) {
        new Thread(() -> {
            try {
                if (!targetDir.exists() && !targetDir.mkdirs()) {
                    callback.onError(L.t("Não foi possível criar a pasta: ") + targetDir.getAbsolutePath());
                    return;
                }

                String fileName = directFilePath != null ? new File(directFilePath).getName() : displayName(context, archiveUri);
                Kind kind;
                try (InputStream in = directFilePath != null ? new FileInputStream(directFilePath)
                        : context.getContentResolver().openInputStream(archiveUri)) {
                    if (in == null) {
                        callback.onError(L.t("Não foi possível abrir o arquivo."));
                        return;
                    }
                    kind = sniff(in, fileName);
                }
                if (kind == Kind.UNKNOWN) {
                    callback.onError(L.t("Formato não reconhecido: ") + fileName + L.t(". Use um arquivo .rar, .zip ou .7z com a pasta do jogo."));
                    return;
                }

                if (kind == Kind.SEVENZ) {
                    if (directFilePath == null) callback.onError(needDirect());
                    else extract7z(new File(directFilePath), targetDir, callback);
                    return;
                }
                if (kind == Kind.RAR) {
                    String rarPath = directFilePath;
                    if (rarPath == null) {
                        // Nunca copiar o .rar antes: eram três vezes o tamanho do jogo ao mesmo tempo (rar, cópia e jogo).
                        callback.onError(needDirect());
                        return;
                    }
                    extractRarNative(context, rarPath, targetDir, callback);
                } else {
                    extractZip(context, archiveUri, directFilePath, targetDir, callback);
                }
            } catch (IOException e) {
                Log.e(TAG, "Falha na extração", e);
                String m = e.getMessage() == null ? e.toString() : e.getMessage();
                if (m.contains("ENOSPC") || m.toLowerCase().contains("no space"))
                    m = L.t("acabou o espaço no aparelho (") + m + ")";
                callback.onError(L.t("Erro na descompactação: ") + m);
            } catch (Exception e) {
                Log.e(TAG, "Falha na extração", e);
                callback.onError(L.t("Erro na descompactação: ") + e);
            } finally {
                File old = new File(context.getCacheDir(), "import_temp.rar");   // sobra das versões que copiavam
                if (old.exists() && !old.delete()) Log.w(TAG, "não apaguei " + old);
            }
        }).start();
    }

    private static String needDirect() {
        return L.t("O app extrai direto do arquivo, sem copiar. Permita o acesso a todos os arquivos e escolha um que esteja no armazenamento do aparelho, não na nuvem.");
    }

    private void extract7z(File archive, File targetDir, Callback callback) throws IOException {
        callback.onPhase(L.t("Extraindo arquivos do jogo…"));
        ExtractProgress.Throttle tick = new ExtractProgress.Throttle(300);
        SevenZip.Result r;
        try {
            r = SevenZip.extract(archive, targetDir, MARGIN, (name, files, done, total) -> {
                if (name.isEmpty() || tick.ready(System.nanoTime() / 1_000_000)) {
                    callback.onBytes(done, total);
                    callback.onProgress(name, files, ExtractProgress.permille(done, total));
                }
                return !isCancelled;
            });
        } catch (SevenZip.NoSpace e) {
            callback.onError(L.t("Sem espaço para extrair: precisa de ") + need(e.need) + L.t(" livres e há ")
                    + need(targetDir.getUsableSpace()) + L.t(". Libere espaço e tente de novo."));
            return;
        } catch (OutOfMemoryError | org.apache.commons.compress.MemoryLimitException e) {
            callback.onError(L.t("Este .7z precisa de mais memória do que o aparelho dá ao app. Compacte de novo com um dicionário menor, ou use .zip ou .rar."));
            return;
        } catch (IOException e) {
            if (!SevenZip.needsPassword(e)) throw e;
            callback.onError(L.t("O arquivo tem senha. Compacte de novo sem senha."));
            return;
        }
        if (r.cancelled) {
            callback.onError(L.t("Extração cancelada pelo usuário."));
            return;
        }
        if (!r.skipped.isEmpty()) Log.w(TAG, "não extraídos do .7z (o celular não usa): " + r.skipped);
        organizeExtractedFolder(targetDir);
        callback.onSuccess(r.files, r.bytes);
    }

    private void extractRarNative(Context context, String rarPath, File targetDir, Callback callback) throws Exception {
        File unrarBin = findExecutableUnrar(context);
        if (!unrarBin.exists() || !unrarBin.canExecute()) {
            callback.onError(L.t("Não encontrei o descompactador (unrar) neste aparelho: ") + unrarBin.getAbsolutePath());
            return;
        }
        long archiveSize = new File(rarPath).length();

        // Retomável: lista o arquivo, apaga o que ficou pela metade (tamanho diferente) e extrai
        // pulando o que já está completo (-o-). Se tudo está numa pasta "game/" (o game.rar), extrai
        // na pasta acima, direto no lugar: antes ia para game/game/ e era movido depois, e uma
        // segunda tentativa deixava uma cópia inteira em game/game/ (o jogo passava de 16 GB).
        callback.onPhase(L.t("Lendo o conteúdo do arquivo…"));
        callback.onProgress(new File(rarPath).getName(), 0, -1);
        java.util.List<RarEntry> entries = listRar(unrarBin, rarPath);
        if (entries.isEmpty()) {
            callback.onError(L.t("Não consegui ler o conteúdo do .rar: o arquivo está corrompido, incompleto ou não é um RAR do jogo."));
            return;
        }
        File base = targetDir;
        boolean wrapped = allUnder(entries, targetDir.getName());
        if (wrapped && targetDir.getParentFile() != null) {
            base = targetDir.getParentFile();
            File nested = new File(targetDir, targetDir.getName());   // sobra das extrações antigas
            if (nested.isDirectory()) {
                callback.onProgress(L.t("Apagando cópia duplicada de uma extração anterior…"), 0, -1);
                GameStorage.deleteTree(nested);
            }
        }
        // Tamanhos esperados na ordem do arquivo (o unrar extrai nessa ordem). O progresso sai do que
        // aparece em disco (ExtractProgress.Frontier), não do texto do unrar: ele escreve o nome, os
        // percentuais (\b\b\b\bNN%) e o "OK" na MESMA linha, que só termina com o arquivo.
        java.util.List<String> fileNames = new java.util.ArrayList<>();
        java.util.List<Long> fileSizes = new java.util.ArrayList<>();
        for (RarEntry e : entries) {
            if (e.dir || e.size < 0) continue;
            fileNames.add(e.name);
            fileSizes.add(e.size);
            File f = new File(base, e.name);
            if (f.isFile() && f.length() != e.size && !f.delete()) {   // pela metade: apaga e extrai de novo
                Log.w(TAG, "não apaguei o arquivo incompleto " + f);
            }
        }
        final File fbase = base;
        String[] nameArr = fileNames.toArray(new String[0]);
        long[] sizeArr = new long[nameArr.length];
        for (int i = 0; i < sizeArr.length; i++) sizeArr[i] = fileSizes.get(i);
        final ExtractProgress.Frontier frontier = new ExtractProgress.Frontier(nameArr, sizeArr, name -> {
            File f = new File(fbase, name);
            return f.isFile() ? f.length() : -1;
        });
        long total = frontier.total();
        long remaining = total - frontier.done();
        base.mkdirs();
        if (base.getUsableSpace() < remaining + MARGIN) {
            callback.onError(L.t("Sem espaço para extrair: precisa de ") + need(remaining + MARGIN) + L.t(" livres e há ")
                    + need(base.getUsableSpace()) + L.t(". Libere espaço e tente de novo."));
            return;
        }
        boolean resume = nameArr.length > 0;
        if (frontier.completedFiles() > 0) Log.i(TAG, "retomando: " + frontier.completedFiles() + " arquivos já completos");

        callback.onPhase(L.t("Extraindo arquivos do jogo…"));
        reportFrontier(frontier, callback);
        ProcessBuilder pb = new ProcessBuilder(
                unrarBin.getAbsolutePath(),
                "x",
                "-y",
                resume ? "-o-" : "-o+",
                rarPath,
                base.getAbsolutePath() + File.separator
        );
        pb.redirectErrorStream(true);
        unrarProcess = pb.start();

        // Atualiza o progresso ~3x/s lendo o disco, enquanto a thread principal só escoa a saída do unrar.
        final java.util.concurrent.atomic.AtomicBoolean running = new java.util.concurrent.atomic.AtomicBoolean(true);
        Thread ticker = new Thread(() -> {
            while (running.get()) {
                try {
                    Thread.sleep(350);
                } catch (InterruptedException e) {
                    return;
                }
                if (running.get()) reportFrontier(frontier, callback);
            }
        }, "re5-extract-progress");
        ticker.setDaemon(true);
        ticker.start();

        ArrayDeque<String> tail = new ArrayDeque<>();   // últimas linhas que não são progresso: a causa de um erro
        int exitCode;
        try {
            try (BufferedReader reader = new BufferedReader(new InputStreamReader(unrarProcess.getInputStream()))) {
                String line;
                while ((line = reader.readLine()) != null) {
                    if (isCancelled) {
                        unrarProcess.destroy();
                        callback.onError(L.t("Extração cancelada pelo usuário."));
                        return;
                    }
                    line = line.replace("\b", "").trim();
                    if (!line.isEmpty() && !line.startsWith("Extracting ") && !line.startsWith("Extraindo ")
                            && !line.startsWith("Creating ") && !line.startsWith("UNRAR") && !line.startsWith("Copyright")
                            && !line.startsWith("Todos") && !line.equals("All OK")) {
                        if (tail.size() >= 4) tail.removeFirst();
                        tail.addLast(line.length() > 160 ? line.substring(0, 160) : line);
                    }
                }
            }
            exitCode = unrarProcess.waitFor();
        } finally {
            running.set(false);
            ticker.interrupt();
        }

        if (exitCode == 0 || exitCode == 1) {
            frontier.poll();
            callback.onBytes(total, total);
            organizeExtractedFolder(targetDir);
            callback.onSuccess(frontier.completedFiles(), archiveSize);
        } else {
            callback.onError(L.t("UnRAR falhou com código de saída: ") + exitCode + unrarHint(exitCode)
                    + (tail.isEmpty() ? "" : "\n" + String.join("\n", tail)));
        }
    }

    private static void reportFrontier(ExtractProgress.Frontier frontier, Callback callback) {
        frontier.poll();
        long done = frontier.done(), total = frontier.total();
        callback.onBytes(done, total);
        callback.onProgress(ExtractProgress.shortName(frontier.currentName()), frontier.completedFiles(),
                ExtractProgress.permille(done, total));
    }

    /** Significado dos códigos do unrar, em português. */
    private static String unrarHint(int code) {
        switch (code) {
            case 3: return " (" + L.t("arquivo corrompido ou senha/CRC errado") + ")";
            case 4: return " (" + L.t("arquivo bloqueado") + ")";
            case 5: return " (" + L.t("erro ao gravar: sem espaço ou sem permissão na pasta do jogo") + ")";
            case 6: return " (" + L.t("não consegui abrir o arquivo") + ")";
            case 7: return " (" + L.t("comando inválido") + ")";
            case 8: return " (" + L.t("sem memória") + ")";
            case 10: return " (" + L.t("nada para extrair") + ")";
            case 255: return " (" + L.t("interrompido") + ")";
            default: return "";
        }
    }

    /** Pasta a mais por fora ("game/", "Resident Evil 5/"...) ou nativePC_MT sem a pasta: GameCheck arruma. */
    private void organizeExtractedFolder(File targetDir) {
        String what = GameCheck.normalize(targetDir);
        if (what != null) Log.i(TAG, "pasta do jogo arrumada: " + what);
    }

    /** Move src para dest juntando pastas (renameTo falha se dest já existe: era a duplicação). */
    private static void mergeInto(File src, File dest) {
        if (src.isDirectory()) {
            if (!dest.exists() && src.renameTo(dest)) return;
            dest.mkdirs();
            File[] kids = src.listFiles();
            if (kids != null) for (File k : kids) mergeInto(k, new File(dest, k.getName()));
            src.delete();
        } else {
            if (dest.exists()) dest.delete();
            if (!src.renameTo(dest)) Log.w(TAG, "não movi " + src + " -> " + dest);
        }
    }

    /** Uma entrada do arquivo (unrar lt): caminho com '/', tamanho, pasta ou não. */
    private static final class RarEntry {
        String name;
        long size = -1;
        boolean dir;
    }

    private static java.util.List<RarEntry> listRar(File unrarBin, String rarPath) {
        java.util.List<RarEntry> out = new java.util.ArrayList<>();
        try {
            Process p = new ProcessBuilder(unrarBin.getAbsolutePath(), "lt", "-c-", rarPath)
                    .redirectErrorStream(true).start();
            RarEntry cur = null;
            try (BufferedReader r = new BufferedReader(new InputStreamReader(p.getInputStream()))) {
                String line;
                while ((line = r.readLine()) != null) {
                    String t = line.trim();
                    if (t.startsWith("Name: ")) {
                        cur = new RarEntry();
                        cur.name = t.substring(6).replace('\\', '/');
                        out.add(cur);
                    } else if (cur != null && t.startsWith("Type: ")) {
                        cur.dir = t.substring(6).trim().equalsIgnoreCase("Directory");
                    } else if (cur != null && t.startsWith("Size: ")) {
                        try { cur.size = Long.parseLong(t.substring(6).trim()); } catch (NumberFormatException ignored) {}
                    }
                }
            }
            p.waitFor();
        } catch (Exception e) {
            Log.w(TAG, "unrar lt: " + e);
        }
        return out;
    }

    private static boolean allUnder(java.util.List<RarEntry> entries, String top) {
        if (entries.isEmpty()) return false;
        for (RarEntry e : entries)
            if (!e.name.equals(top) && !e.name.startsWith(top + "/")) return false;
        return true;
    }

    /** Conta os bytes lidos do .zip (comprimidos): dá a porcentagem sem saber o tamanho de cada entrada. */
    private static final class CountingStream extends FilterInputStream {
        long count;
        CountingStream(InputStream in) { super(in); }
        @Override public int read() throws IOException { int b = super.read(); if (b >= 0) count++; return b; }
        @Override public int read(byte[] b, int o, int l) throws IOException { int n = super.read(b, o, l); if (n > 0) count += n; return n; }
        @Override public long skip(long n) throws IOException { long s = super.skip(n); if (s > 0) count += s; return s; }
    }

    private void extractZip(Context context, Uri archiveUri, String directPath, File targetDir, Callback callback) throws Exception {
        InputStream rawInput = directPath != null ? new FileInputStream(directPath) : context.getContentResolver().openInputStream(archiveUri);
        if (rawInput == null) {
            callback.onError(L.t("Não foi possível abrir o arquivo ZIP selecionado."));
            return;
        }
        long archiveSize = directPath != null ? new File(directPath).length() : uriSize(context, archiveUri);
        if (archiveSize > 0 && targetDir.getUsableSpace() < archiveSize + MARGIN) {
            rawInput.close();
            callback.onError(L.t("Sem espaço para extrair: precisa de pelo menos ") + need(archiveSize + MARGIN) + L.t(" livres e há ")
                    + need(targetDir.getUsableSpace()) + L.t(". Libere espaço e tente de novo."));
            return;
        }

        callback.onPhase(L.t("Extraindo arquivos do jogo…"));
        long totalBytesExtracted = 0;
        int fileCount = 0;
        byte[] buffer = new byte[BUFFER_SIZE];
        CountingStream counter = new CountingStream(new BufferedInputStream(rawInput, BUFFER_SIZE));
        String canonicalDest = targetDir.getCanonicalPath();

        try (ZipInputStream zis = new ZipInputStream(counter)) {
            ZipEntry entry;
            while ((entry = zis.getNextEntry()) != null) {
                if (isCancelled) {
                    callback.onError(L.t("Extração cancelada pelo usuário."));
                    return;
                }

                String entryName = entry.getName();
                File targetFile = new File(targetDir, entryName);

                String canonicalTarget = targetFile.getCanonicalPath();
                if (!canonicalTarget.startsWith(canonicalDest + File.separator) && !canonicalTarget.equals(canonicalDest)) {
                    zis.closeEntry();
                    continue;
                }
                int permille = ExtractProgress.permille(counter.count, archiveSize);
                callback.onBytes(counter.count, archiveSize);

                if (entry.isDirectory()) {
                    if (!targetFile.exists()) targetFile.mkdirs();
                } else {
                    File parent = targetFile.getParentFile();
                    if (parent != null && !parent.exists()) parent.mkdirs();
                    // Retomada: pula o que já tem o mesmo tamanho, mas nunca o pacote do jogo decompilado (re5pack/) nem
                    // arquivo pequeno: o manifest.json novo tem o mesmo tamanho do velho e ficava o velho (lib_size errado).
                    if (entry.getSize() >= (1 << 20) && !entryName.startsWith("re5pack/")
                            && targetFile.isFile() && targetFile.length() == entry.getSize()) {
                        fileCount++;   // já extraído numa tentativa anterior
                        zis.closeEntry();
                        callback.onProgress(entryName, fileCount, permille);
                        continue;
                    }

                    ExtractProgress.Throttle tick = new ExtractProgress.Throttle(300);
                    try (BufferedOutputStream bos = new BufferedOutputStream(new FileOutputStream(targetFile), BUFFER_SIZE)) {
                        int len;
                        while ((len = zis.read(buffer)) > 0) {
                            if (isCancelled) {
                                callback.onError(L.t("Extração cancelada."));
                                return;
                            }
                            bos.write(buffer, 0, len);
                            totalBytesExtracted += len;
                            if (tick.ready(System.nanoTime() / 1_000_000)) {   // arquivos grandes não ficam parados
                                callback.onBytes(counter.count, archiveSize);
                                callback.onProgress(entryName, fileCount, ExtractProgress.permille(counter.count, archiveSize));
                            }
                        }
                    }
                    fileCount++;
                }
                zis.closeEntry();

                callback.onProgress(entryName, fileCount, permille);
            }
        }

        callback.onBytes(archiveSize, archiveSize);
        organizeExtractedFolder(targetDir);
        callback.onSuccess(fileCount, totalBytesExtracted);
    }
}
