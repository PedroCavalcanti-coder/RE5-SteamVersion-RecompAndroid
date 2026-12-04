package com.re5.recompiled;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileReader;
import java.text.DateFormat;
import java.util.Date;
import java.util.HashMap;
import java.util.Map;

/**
 * Conquistas do jogo: catálogo com títulos e descrições nossos (curtos, escritos para o app; não são os textos
 * oficiais) e leitura do arquivo que o runtime grava.
 *
 * O runtime (steam_api.c, ISteamUserStats) desbloqueia pelo nome de API que o jogo passa (os 70 "ACH_..." da tabela
 * do executável) e grava em user/drive_c/Users/Player/SteamCloud/21690/conquistas.txt, linhas "A nome unix-hex".
 * A ordem do catálogo é a da tabela do jogo. Textos em português; L.t traduz.
 */
public final class Achievements {

    private Achievements() {}

    /** Nome de API, título, descrição. Capítulos: título e descrição montados por chapterTitle/chapterDesc. */
    private static final String[][] LIST = {
            {"ACH_CHAPTER11_CLEAR", null, null},
            {"ACH_CHAPTER12_CLEAR", null, null},
            {"ACH_CHAPTER21_CLEAR", null, null},
            {"ACH_CHAPTER22_CLEAR", null, null},
            {"ACH_CHAPTER23_CLEAR", null, null},
            {"ACH_CHAPTER31_CLEAR", null, null},
            {"ACH_CHAPTER32_CLEAR", null, null},
            {"ACH_CHAPTER33_CLEAR", null, null},
            {"ACH_CHAPTER41_CLEAR", null, null},
            {"ACH_CHAPTER42_CLEAR", null, null},
            {"ACH_CHAPTER51_CLEAR", null, null},
            {"ACH_CHAPTER52_CLEAR", null, null},
            {"ACH_CHAPTER53_CLEAR", null, null},
            {"ACH_CHAPTER61_CLEAR", null, null},
            {"ACH_CHAPTER62_CLEAR", null, null},
            {"ACH_CHAPTER63_CLEAR", null, null},
            {"ACH_AMATEUR_PLAYER", "Primeiros passos", "Termine a campanha no Amador."},
            {"ACH_NORMAL_PLAYER", "Missão cumprida", "Termine a campanha no Normal."},
            {"ACH_PROFESSIONAL_PLAYER", "Profissional", "Termine a campanha no Profissional."},
            {"ACH_AGENT_PLAYER", "Agente experiente", "Termine a campanha no Veterano."},
            {"ACH_EGG_COMPLETE", "Ninho completo", "Obtenha todos os tipos de ovo."},
            {"ACH_COSTUME_COMPLETE", "Guarda-roupa", "Libere todas as roupas extras."},
            {"ACH_WEAPON_COMPLETE", "Arsenal", "Obtenha todas as armas."},
            {"ACH_UPGRADE_COMPLETE", "No limite", "Melhore uma arma ao máximo."},
            {"ACH_TREASURE_COMPLETE", "Caçador de tesouros", "Encontre todos os tesouros."},
            {"ACH_COIN_COMPLETE", "Colecionador", "Junte todos os emblemas escondidos."},
            {"ACH_FIGURE_COMPLETE", "Vitrine", "Libere todas as figuras."},
            {"ACH_HELPER", "Mão amiga", "Ajude o parceiro muitas vezes."},
            {"ACH_LIFESAVER", "Salva-vidas", "Tire o parceiro do perigo muitas vezes."},
            {"ACH_CRITICAL_SNIPE", "Olho de águia", "Acerte tiros críticos com o rifle de precisão."},
            {"ACH_KNIFE_MANIA", "Lâmina afiada", "Derrote muitos inimigos com a faca."},
            {"ACH_THUNDERBOLT", "Descarga", "Derrote muitos inimigos com o bastão elétrico."},
            {"ACH_GATLING_SOLDIER", "Chuva de balas", "Derrote muitos inimigos com a metralhadora giratória."},
            {"ACH_BOW_SOLDIER", "Arqueiro", "Derrote muitos inimigos com o arco."},
            {"ACH_MATERIAL_COMBAT", "Corpo a corpo", "Derrote muitos inimigos com golpes corpo a corpo."},
            {"ACH_COMBO_ATTACK", "Dupla afinada", "Faça ataques em dupla com o parceiro."},
            {"ACH_ASCENSION", "Ascensão", "Um feito especial da campanha."},
            {"ACH_HOTSHOT", "Pontaria certeira", "Mostre pontaria certeira em combate."},
            {"ACH_INSIGHT", "Perspicácia", "Vença um desafio com um jeito esperto."},
            {"ACH_MEAT_SHOWER", "Chuva de carne", "Despedace vários inimigos de uma vez."},
            {"ACH_WEAK_POINT", "Ponto fraco", "Acerte o ponto fraco de um inimigo."},
            {"ACH_ELECTRO_SHOCK", "Alta voltagem", "Derrote inimigos com eletricidade."},
            {"ACH_SEA_OF_FIRE", "Mar de fogo", "Derrote inimigos com fogo."},
            {"ACH_EXPLOSION", "Explosivo", "Derrote vários inimigos numa explosão."},
            {"ACH_STAND_PLAY", "Exibido", "Vença um combate de um jeito ousado."},
            {"ACH_FATE", "Destino", "Supere um momento decisivo da campanha."},
            {"ACH_CRASH_MAKER", "Bate e quebra", "Cause uma batida destruidora."},
            {"ACH_KILLER_SMELL", "Faro mortal", "Vença um inimigo de um jeito inesperado."},
            {"ACH_HEART_ATTACK", "Coração na mão", "Acerte em cheio o coração de um inimigo."},
            {"ACH_TRUE_TRUST", "Confiança total", "Conte com o parceiro até o fim."},
            {"ACH_SLAYERS", "Caçador", "Vença uma partida de Slayers no Versus."},
            {"ACH_SURVIVORS", "Sobrevivente", "Vença uma partida de Survivors no Versus."},
            {"ACH_TEAM_SLAYERS", "Caçadores em equipe", "Vença uma partida de Team Slayers no Versus."},
            {"ACH_TEAM_SURVIVORS", "Sobreviventes em equipe", "Vença uma partida de Team Survivors no Versus."},
            {"ACH_COMBO_MASTER", "Mestre do combo", "Faça um combo alto nos Mercenários."},
            {"ACH_COMBO_MASTER_DUO", "Combo em dupla", "Faça um combo alto nos Mercenários em dupla."},
            {"ACH_SCORE_ATTACK", "Pontuação alta", "Faça muitos pontos nos Mercenários."},
            {"ACH_SCORE_ATTACK_DUO", "Pontuação em dupla", "Faça muitos pontos nos Mercenários em dupla."},
            {"ACH_CHARACTER_COMPLETE", "Elenco completo", "Libere todos os personagens dos Mercenários."},
            {"ACH_VAIR_KNUCKLE", "Punho de ferro", "Mostre força bruta num desafio."},
            {"ACH_LN_CLEAR", "Pesadelo superado", "Termine Lost in Nightmares."},
            {"ACH_LN_CLEAR_S", "Pesadelo nota S", "Termine Lost in Nightmares com nota S."},
            {"ACH_LN_CLEAR_PRO", "Pesadelo profissional", "Termine Lost in Nightmares no Profissional."},
            {"ACH_WESKERS_FURY", "Fúria do vilão", "Sobreviva à fúria do vilão em Lost in Nightmares."},
            {"ACH_SCORE_HANTER", "Caçador de pontos", "Faça muitos pontos nos Mercenários."},
            {"ACH_DE_CLEAR", "Fuga", "Termine Desperate Escape."},
            {"ACH_DE_CLEAR_S", "Fuga nota S", "Termine Desperate Escape com nota S."},
            {"ACH_DE_CLEAR_PRO", "Fuga profissional", "Termine Desperate Escape no Profissional."},
            {"ACH_BATTLE_MASTER", "Mestre de batalha", "Mostre domínio total em combate."},
            {"ACH_HEAD_HUNTING", "Caça de cabeças", "Acerte muitos tiros na cabeça."},
    };

    public static int count() { return LIST.length; }

    public static String api(int i) { return LIST[i][0]; }

    /** "ACH_CHAPTER23_CLEAR" -> "2-3"; null se não for capítulo. */
    private static String chapter(String api) {
        if (!api.startsWith("ACH_CHAPTER") || api.length() < 13) return null;
        return api.charAt(11) + "-" + api.charAt(12);
    }

    public static String title(int i) {
        String ch = chapter(LIST[i][0]);
        return ch != null ? String.format(L.t("Capítulo %s"), ch) : L.t(LIST[i][1]);
    }

    public static String desc(int i) {
        String ch = chapter(LIST[i][0]);
        return ch != null ? String.format(L.t("Termine o capítulo %s."), ch) : L.t(LIST[i][2]);
    }

    /** Índice no catálogo pelo nome de API; -1 se for um nome que o catálogo não tem. */
    public static int indexOf(String api) {
        for (int i = 0; i < LIST.length; i++) if (LIST[i][0].equals(api)) return i;
        return -1;
    }

    /** Título para o aviso; nome cru se não estiver no catálogo (não esconde o que o jogo mandou). */
    public static String titleOf(String api) {
        int i = indexOf(api);
        return i >= 0 ? title(i) : api;
    }

    public static File file(File gameDir) {
        return new File(gameDir, "user/drive_c/Users/Player/SteamCloud/21690/conquistas.txt");
    }

    /** Nome de API -> hora do desbloqueio (ms). Sem arquivo = nada desbloqueado. */
    public static Map<String, Long> unlocked(File gameDir) {
        Map<String, Long> out = new HashMap<>();
        try (BufferedReader br = new BufferedReader(new FileReader(file(gameDir)))) {
            String l;
            while ((l = br.readLine()) != null) {
                String[] p = l.trim().split("\\s+");
                if (p.length != 3 || !p[0].equals("A")) continue;
                try {
                    out.put(p[1], Long.parseLong(p[2], 16) * 1000L);
                } catch (NumberFormatException ignored) {
                }
            }
        } catch (Exception ignored) {
        }
        return out;
    }

    /** Quantas do catálogo estão desbloqueadas. */
    public static int unlockedCount(Map<String, Long> m) {
        int n = 0;
        for (String[] a : LIST) if (m.containsKey(a[0])) n++;
        return n;
    }

    public static String formatDate(long ms) {
        return DateFormat.getDateTimeInstance(DateFormat.MEDIUM, DateFormat.SHORT).format(new Date(ms));
    }
}
