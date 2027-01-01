#include "i18n.h"
#include "config.h"

#include <coreinit/userconfig.h>
#include <nn/sl/sl_cpp.h>

#include <cstdio>
#include <cstring>

static const char *const LANG_CODES[LANG_COUNT] = {
    "es", "en", "fr", "de", "it", "pt", "nl", "ja"
};

static const char *const LANG_NAMES[LANG_COUNT] = {
    "Español", "English", "Français", "Deutsch", "Italiano", "Português", "Nederlands", "日本語 (Japanese)"
};

static char s_consoleLang[8] = "en";
static bool s_consoleLangReady = false;

int lang_index(const char *code) {
    if (!code || !code[0]) return -1;
    for (int i = 0; i < LANG_COUNT; i++) {
        if (strcmp(code, LANG_CODES[i]) == 0) return i;
    }
    return -1;
}

bool lang_valid(const char *code) {
    return lang_index(code) >= 0;
}

const char *lang_code(int idx) {
    if (idx < 0 || idx >= LANG_COUNT) return "en";
    return LANG_CODES[idx];
}

const char *lang_name(int idx) {
    if (idx < 0 || idx >= LANG_COUNT) return "English";
    return LANG_NAMES[idx];
}

static const char *map_sys_lang(uint32_t sysLang) {
    switch (sysLang) {
        case nn::sl::Japanese:   return "ja";
        case nn::sl::English:    return "en";
        case nn::sl::French:     return "fr";
        case nn::sl::German:     return "de";
        case nn::sl::Italian:    return "it";
        case nn::sl::Spanish:    return "es";
        case nn::sl::Dutch:      return "nl";
        case nn::sl::Portuguese: return "pt";
        default:                 return "en"; // unsupported console language -> English
    }
}

const char *detect_console_lang() {
    alignas(0x40) static UCSysConfig s_ucCfg;
    alignas(0x40) static uint32_t s_ucLang = nn::sl::English;

    memset(&s_ucCfg, 0, sizeof(s_ucCfg));
    strcpy(s_ucCfg.name, "cafe.language");
    s_ucCfg.access   = 0x777;
    s_ucCfg.dataType = UC_DATATYPE_UNSIGNED_INT;
    s_ucCfg.dataSize = sizeof(s_ucLang);
    s_ucLang         = nn::sl::English;
    s_ucCfg.data     = &s_ucLang;

    const char *detected = "en";
    UCHandle h = UCOpen();
    if (h >= 0) {
        if (UCReadSysConfig(h, 1, &s_ucCfg) == UC_ERROR_OK && s_ucCfg.error == UC_ERROR_OK) {
            detected = map_sys_lang(s_ucLang);
        }
        UCClose(h);
    }
    snprintf(s_consoleLang, sizeof(s_consoleLang), "%s", detected);
    s_consoleLangReady = true;
    return s_consoleLang;
}

const char *console_lang_cached() {
    if (!s_consoleLangReady) return "en";
    return s_consoleLang;
}

int current_lang_idx() {
    int idx = lang_index(g_cfg.lang);
    return idx >= 0 ? idx : LANG_EN;
}

static const char *const STRINGS[STR_COUNT][LANG_COUNT] = {
    [STR_CFG_ENABLED] = {
        "Activar The Wii U Eshop",
        "Enable The Wii U Eshop",
        "Activer The Wii U Eshop",
        "The Wii U Eshop aktivieren",
        "Attiva The Wii U Eshop",
        "Ativar The Wii U Eshop",
        "The Wii U Eshop inschakelen",
        "The Wii U Eshopを有効にする"
    },
    [STR_CFG_LOGGING] = {
        "Activar registros (wiiu/wiiu-eshop)",
        "Enable logging (wiiu/wiiu-eshop)",
        "Activer les journaux (wiiu/wiiu-eshop)",
        "Protokollierung aktivieren (wiiu/wiiu-eshop)",
        "Abilita i registri (wiiu/wiiu-eshop)",
        "Ativar registos (wiiu/wiiu-eshop)",
        "Logboekregistratie inschakelen (wiiu/wiiu-eshop)",
        "ログを有効にする (wiiu/wiiu-eshop)"
    },
    [STR_CFG_ACCOUNT_COMPAT] = {
        "Permitir abrir la eShop sin NNID/PNID",
        "Allow eShop launch without NNID/PNID",
        "Autoriser l'ouverture de l'eShop sans NNID/PNID",
        "eShop-Start ohne NNID/PNID erlauben",
        "Consenti l'avvio dell'eShop senza NNID/PNID",
        "Permitir abrir a eShop sem NNID/PNID",
        "eShop starten zonder NNID/PNID toestaan",
        "NNID/PNIDなしでeShopを起動する"
    },
    [STR_CFG_BGM] = {
        "Música de fondo",
        "Background music",
        "Musique de fond",
        "Hintergrundmusik",
        "Musica di sottofondo",
        "Música de fundo",
        "Achtergrondmuziek",
        "BGM"
    },
    [STR_BGM_AUTO] = {
        "Automática (temporada)",
        "Automatic (seasonal)",
        "Automatique (saison)",
        "Automatisch (Saison)",
        "Automatica (stagione)",
        "Automática (temporada)",
        "Automatisch (seizoen)",
        "自動 (季節)"
    },
    [STR_BGM_MAIN] = {
        "Principal",
        "Main",
        "Principale",
        "Hauptmusik",
        "Principale",
        "Principal",
        "Hoofdmuziek",
        "メイン"
    },
    [STR_BGM_SETTING] = {
        "Configuración",
        "Settings",
        "Paramètres",
        "Einstellungen",
        "Impostazioni",
        "Configurações",
        "Instellingen",
        "設定"
    },
    [STR_BGM_BOOT] = {
        "Inicio",
        "Start-up",
        "Démarrage",
        "Start",
        "Avvio",
        "Início",
        "Opstarten",
        "起動"
    },
    [STR_CFG_LANG] = {
        "Idioma",
        "Language",
        "Langue",
        "Sprache",
        "Lingua",
        "Idioma",
        "Taal",
        "言語"
    },
    [STR_CFG_REBUILD] = {
        "Volver a leer los juegos instalados al cerrar",
        "Rescan installed games on close",
        "Rechercher les jeux installés à la fermeture",
        "Installierte Spiele beim Schließen neu einlesen",
        "Rileggi i giochi installati alla chiusura",
        "Reler os jogos instalados ao fechar",
        "Geïnstalleerde spellen opnieuw scannen bij sluiten",
        "閉じる時にインストール済みソフトを再読み込み"
    },
    [STR_CFG_FOOTER] = {
        "The Wii U Eshop v1.0.0 - tienda integrada: descargas NUS sin servidor",
        "The Wii U Eshop v1.0.0 - built-in store: NUS downloads, no server",
        "The Wii U Eshop v1.0.0 - boutique intégrée : téléchargements NUS sans serveur",
        "The Wii U Eshop v1.0.0 - eingebauter Shop: NUS-Downloads ohne Server",
        "The Wii U Eshop v1.0.0 - negozio integrato: download NUS senza server",
        "The Wii U Eshop v1.0.0 - loja integrada: transferências NUS sem servidor",
        "The Wii U Eshop v1.0.0 - ingebouwde winkel: NUS-downloads zonder server",
        "The Wii U Eshop v1.0.0 - 内蔵ショップ：サーバー不要のNUSダウンロード"
    },
    [STR_NOTE_ASSETS_READY] = {
        "The Wii U Eshop: aspecto original de la eShop listo",
        "The Wii U Eshop: original eShop look ready",
        "The Wii U Eshop : apparence originale de l'eShop prête",
        "The Wii U Eshop: originales eShop-Design bereit",
        "The Wii U Eshop: aspetto originale dell'eShop pronto",
        "The Wii U Eshop: visual original da eShop pronto",
        "The Wii U Eshop: originele eShop-stijl gereed",
        "The Wii U Eshop: 元のeShopのデザイン準備完了"
    },
    [STR_NOTE_STORE_READY] = {
        "The Wii U Eshop: archivos de la tienda listos",
        "The Wii U Eshop: store files ready",
        "The Wii U Eshop : fichiers du magasin prêts",
        "The Wii U Eshop: Store-Dateien bereit",
        "The Wii U Eshop: file del negozio pronti",
        "The Wii U Eshop: ficheiros da loja prontos",
        "The Wii U Eshop: winkelbestanden gereed",
        "The Wii U Eshop: ストアのファイル準備完了"
    },
    [STR_NOTE_STORE_START] = {
        "The Wii U Eshop: preparando la tienda. Permanece en el menú de Wii U.",
        "The Wii U Eshop: setting up the store. Stay on the Wii U Menu.",
        "The Wii U Eshop : préparation du magasin. Restez sur le menu Wii U.",
        "The Wii U Eshop: Shop wird vorbereitet. Bleiben Sie im Wii U-Menü.",
        "The Wii U Eshop: preparazione del negozio. Resta nel menu Wii U.",
        "The Wii U Eshop: a preparar a loja. Fique no menu da Wii U.",
        "The Wii U Eshop: winkel wordt voorbereid. Blijf in het Wii U-menu.",
        "The Wii U Eshop: ストアを準備中です。Wii Uメニューのままにしてください。"
    },
    [STR_NOTE_STORE_DOWNLOAD] = {
        "The Wii U Eshop: descargando archivos %u%%",
        "The Wii U Eshop: downloading files %u%%",
        "The Wii U Eshop : téléchargement des fichiers %u%%",
        "The Wii U Eshop: Dateien werden heruntergeladen %u%%",
        "The Wii U Eshop: scaricamento file %u%%",
        "The Wii U Eshop: a transferir ficheiros %u%%",
        "The Wii U Eshop: bestanden downloaden %u%%",
        "The Wii U Eshop: ファイルをダウンロード中 %u%%"
    },
    [STR_NOTE_STORE_PROGRESS] = {
        "The Wii U Eshop: tienda %u%%, quedan unos %u min",
        "The Wii U Eshop: store setup %u%%, about %u min left",
        "The Wii U Eshop : magasin %u%%, encore %u min environ",
        "The Wii U Eshop: Shop %u%%, noch ca. %u Min.",
        "The Wii U Eshop: negozio %u%%, mancano circa %u min",
        "The Wii U Eshop: loja %u%%, faltam cerca de %u min",
        "The Wii U Eshop: winkel %u%%, nog circa %u min",
        "The Wii U Eshop: ストア準備 %u%%、残り約%u分"
    },
    [STR_NOTE_STORE_CHECK] = {
        "The Wii U Eshop: comprobando la descarga %u%%",
        "The Wii U Eshop: checking download %u%%",
        "The Wii U Eshop : vérification du téléchargement %u%%",
        "The Wii U Eshop: Download wird geprüft %u%%",
        "The Wii U Eshop: controllo del download %u%%",
        "The Wii U Eshop: a verificar a transferência %u%%",
        "The Wii U Eshop: download wordt gecontroleerd %u%%",
        "The Wii U Eshop: ダウンロードを確認中 %u%%"
    },
    [STR_NOTE_STORE_FINISH] = {
        "The Wii U Eshop: terminando la preparación de la tienda...",
        "The Wii U Eshop: finishing store setup...",
        "The Wii U Eshop : fin de la préparation du magasin...",
        "The Wii U Eshop: Shop-Einrichtung wird abgeschlossen...",
        "The Wii U Eshop: completamento della preparazione...",
        "The Wii U Eshop: a concluir a preparação da loja...",
        "The Wii U Eshop: winkelvoorbereiding wordt afgerond...",
        "The Wii U Eshop: ストアの準備を仕上げています..."
    },
    [STR_NOTE_STORE_PAUSED] = {
        "The Wii U Eshop: preparación en pausa al %u%%, quedan unos %u min. Vuelve al menú de Wii U.",
        "The Wii U Eshop: setup paused at %u%%, about %u min left. Return to the Wii U Menu.",
        "The Wii U Eshop : préparation en pause à %u%%, encore %u min environ. Revenez au menu Wii U.",
        "The Wii U Eshop: Einrichtung pausiert bei %u%%, noch ca. %u Min. Kehren Sie ins Wii U-Menü zurück.",
        "The Wii U Eshop: preparazione in pausa al %u%%, mancano circa %u min. Torna al menu Wii U.",
        "The Wii U Eshop: preparação em pausa a %u%%, faltam cerca de %u min. Volte ao menu da Wii U.",
        "The Wii U Eshop: voorbereiding gepauzeerd op %u%%, nog circa %u min. Ga terug naar het Wii U-menu.",
        "The Wii U Eshop: 準備を%u%%で一時停止中、残り約%u分。Wii Uメニューに戻ってください。"
    },
    [STR_NOTE_STORE_PAUSED_PLAIN] = {
        "The Wii U Eshop: preparación en pausa. Vuelve al menú de Wii U para terminar.",
        "The Wii U Eshop: setup paused. Return to the Wii U Menu to finish.",
        "The Wii U Eshop : préparation en pause. Revenez au menu Wii U pour finir.",
        "The Wii U Eshop: Einrichtung pausiert. Kehren Sie zum Fertigstellen ins Wii U-Menü zurück.",
        "The Wii U Eshop: preparazione in pausa. Torna al menu Wii U per finire.",
        "The Wii U Eshop: preparação em pausa. Volte ao menu da Wii U para concluir.",
        "The Wii U Eshop: voorbereiding gepauzeerd. Ga terug naar het Wii U-menu om verder te gaan.",
        "The Wii U Eshop: 準備を一時停止中です。続けるにはWii Uメニューに戻ってください。"
    },
    [STR_NOTE_STORE_PAUSED_CHECK] = {
        "The Wii U Eshop: preparación en pausa al comprobar la descarga (%u%%). Vuelve al menú de Wii U.",
        "The Wii U Eshop: setup paused while checking the download (%u%%). Return to the Wii U Menu.",
        "The Wii U Eshop : préparation en pause pendant la vérification du téléchargement (%u%%). Revenez au menu Wii U.",
        "The Wii U Eshop: Einrichtung pausiert beim Prüfen des Downloads (%u%%). Kehren Sie ins Wii U-Menü zurück.",
        "The Wii U Eshop: preparazione in pausa durante il controllo del download (%u%%). Torna al menu Wii U.",
        "The Wii U Eshop: preparação em pausa ao verificar a transferência (%u%%). Volte ao menu da Wii U.",
        "The Wii U Eshop: voorbereiding gepauzeerd bij het controleren van de download (%u%%). Ga terug naar het Wii U-menu.",
        "The Wii U Eshop: ダウンロード確認中に準備を一時停止しました（%u%%）。Wii Uメニューに戻ってください。"
    },
    [STR_NOTE_STORE_FAILED] = {
        "The Wii U Eshop: falló la preparación. Comprueba Internet y el espacio en la SD. Reintentando.",
        "The Wii U Eshop: setup failed. Check Internet and SD space. Retrying.",
        "The Wii U Eshop : échec de la préparation. Vérifiez Internet et l'espace SD. Nouvel essai.",
        "The Wii U Eshop: Einrichtung fehlgeschlagen. Internet und SD-Speicher prüfen. Neuer Versuch.",
        "The Wii U Eshop: preparazione non riuscita. Controlla Internet e lo spazio SD. Riprovo.",
        "The Wii U Eshop: preparação falhou. Verifique a Internet e o espaço no SD. A tentar de novo.",
        "The Wii U Eshop: voorbereiding mislukt. Controleer internet en SD-ruimte. Opnieuw proberen.",
        "The Wii U Eshop: 準備に失敗しました。インターネットとSDの空き容量を確認してください。再試行します。"
    },
    [STR_NOTE_STORE_ART_START] = {
        "The Wii U Eshop: tienda lista. Descargando arte adicional en segundo plano.",
        "The Wii U Eshop: store ready. Getting extra artwork in the background.",
        "The Wii U Eshop : magasin prêt. Téléchargement des illustrations supplémentaires en arrière-plan.",
        "The Wii U Eshop: Shop bereit. Zusätzliche Bilder werden im Hintergrund geladen.",
        "The Wii U Eshop: negozio pronto. Scaricamento delle immagini aggiuntive in background.",
        "The Wii U Eshop: loja pronta. A transferir arte adicional em segundo plano.",
        "The Wii U Eshop: winkel gereed. Extra afbeeldingen worden op de achtergrond gedownload.",
        "The Wii U Eshop: ストア準備完了。追加の画像をバックグラウンドで取得中です。"
    },
    [STR_NOTE_STORE_ART_DOWNLOAD] = {
        "The Wii U Eshop: descargando arte adicional %u%%",
        "The Wii U Eshop: downloading extra artwork %u%%",
        "The Wii U Eshop : téléchargement des illustrations supplémentaires %u%%",
        "The Wii U Eshop: zusätzliche Bilder werden geladen %u%%",
        "The Wii U Eshop: scaricamento immagini aggiuntive %u%%",
        "The Wii U Eshop: a transferir arte adicional %u%%",
        "The Wii U Eshop: extra afbeeldingen downloaden %u%%",
        "The Wii U Eshop: 追加画像をダウンロード中 %u%%"
    },
    [STR_NOTE_STORE_ART_PROGRESS] = {
        "The Wii U Eshop: arte adicional %u%%, quedan unos %u min",
        "The Wii U Eshop: extra artwork %u%%, about %u min left",
        "The Wii U Eshop : illustrations supplémentaires %u%%, encore %u min environ",
        "The Wii U Eshop: zusätzliche Bilder %u%%, noch ca. %u Min.",
        "The Wii U Eshop: immagini aggiuntive %u%%, mancano circa %u min",
        "The Wii U Eshop: arte adicional %u%%, faltam cerca de %u min",
        "The Wii U Eshop: extra afbeeldingen %u%%, nog circa %u min",
        "The Wii U Eshop: 追加画像 %u%%、残り約%u分"
    },
    [STR_NOTE_STORE_ART_CHECK] = {
        "The Wii U Eshop: comprobando arte adicional %u%%",
        "The Wii U Eshop: checking extra artwork %u%%",
        "The Wii U Eshop : vérification des illustrations supplémentaires %u%%",
        "The Wii U Eshop: zusätzliche Bilder werden geprüft %u%%",
        "The Wii U Eshop: controllo immagini aggiuntive %u%%",
        "The Wii U Eshop: a verificar arte adicional %u%%",
        "The Wii U Eshop: extra afbeeldingen controleren %u%%",
        "The Wii U Eshop: 追加画像を確認中 %u%%"
    },
    [STR_NOTE_STORE_ART_READY] = {
        "The Wii U Eshop: arte adicional listo",
        "The Wii U Eshop: extra artwork ready",
        "The Wii U Eshop : illustrations supplémentaires prêtes",
        "The Wii U Eshop: zusätzliche Bilder bereit",
        "The Wii U Eshop: immagini aggiuntive pronte",
        "The Wii U Eshop: arte adicional pronta",
        "The Wii U Eshop: extra afbeeldingen gereed",
        "The Wii U Eshop: 追加画像の準備完了"
    },
    [STR_NOTE_STORE_ART_RETRY] = {
        "The Wii U Eshop: falló el arte adicional. La tienda funciona. Reintentando.",
        "The Wii U Eshop: extra artwork failed. The store works. Retrying.",
        "The Wii U Eshop : échec des illustrations supplémentaires. Le magasin fonctionne. Nouvel essai.",
        "The Wii U Eshop: zusätzliche Bilder fehlgeschlagen. Der Shop funktioniert. Neuer Versuch.",
        "The Wii U Eshop: immagini aggiuntive non riuscite. Il negozio funziona. Riprovo.",
        "The Wii U Eshop: arte adicional falhou. A loja funciona. A tentar de novo.",
        "The Wii U Eshop: extra afbeeldingen mislukt. De winkel werkt. Opnieuw proberen.",
        "The Wii U Eshop: 追加画像の取得に失敗しました。ストアは利用できます。再試行します。"
    },
    [STR_NOTE_PREPARE] = {
        "The Wii U Eshop: preparando la lista de juegos...",
        "The Wii U Eshop: preparing game list...",
        "The Wii U Eshop : préparation de la liste des jeux...",
        "The Wii U Eshop: Spieleliste wird vorbereitet...",
        "The Wii U Eshop: preparazione elenco giochi...",
        "The Wii U Eshop: preparando a lista de jogos...",
        "The Wii U Eshop: spellijst voorbereiden...",
        "The Wii U Eshop: ソフト一覧を準備中..."
    },
    [STR_NOTE_READ_ERR] = {
        "The Wii U Eshop: error al leer los juegos",
        "The Wii U Eshop: error reading games",
        "The Wii U Eshop : erreur de lecture des jeux",
        "The Wii U Eshop: Fehler beim Lesen der Spiele",
        "The Wii U Eshop: errore nella lettura dei giochi",
        "The Wii U Eshop: erro ao ler os jogos",
        "The Wii U Eshop: fout bij het lezen van spellen",
        "The Wii U Eshop: ソフトの読み込みエラー"
    },
    [STR_NOTE_READING] = {
        "The Wii U Eshop: leyendo juegos %u/%u",
        "The Wii U Eshop: reading games %u/%u",
        "The Wii U Eshop : lecture des jeux %u/%u",
        "The Wii U Eshop: lese Spiele %u/%u",
        "The Wii U Eshop: lettura giochi %u/%u",
        "The Wii U Eshop: lendo jogos %u/%u",
        "The Wii U Eshop: spellen lezen %u/%u",
        "The Wii U Eshop: ソフト読み込み中 %u/%u"
    },
    [STR_NOTE_ICONS] = {
        "The Wii U Eshop: copiando iconos %u/%u",
        "The Wii U Eshop: copying icons %u/%u",
        "The Wii U Eshop : copie des icônes %u/%u",
        "The Wii U Eshop: kopiere Symbole %u/%u",
        "The Wii U Eshop: copia icone %u/%u",
        "The Wii U Eshop: copiando ícones %u/%u",
        "The Wii U Eshop: pictogrammen kopiëren %u/%u",
        "The Wii U Eshop: アイコンをコピー中 %u/%u"
    },
    [STR_NOTE_SIZES] = {
        "The Wii U Eshop: midiendo el tamaño de los juegos %u/%u",
        "The Wii U Eshop: measuring game sizes %u/%u",
        "The Wii U Eshop : mesure de la taille des jeux %u/%u",
        "The Wii U Eshop: messe Spielgrößen %u/%u",
        "The Wii U Eshop: calcolo dimensioni giochi %u/%u",
        "The Wii U Eshop: medindo o tamanho dos jogos %u/%u",
        "The Wii U Eshop: spelgroottes meten %u/%u",
        "The Wii U Eshop: ソフト容量を計測中 %u/%u"
    },
    [STR_NOTE_LIST_READY] = {
        "The Wii U Eshop: lista de juegos lista (%d)",
        "The Wii U Eshop: game list ready (%d)",
        "The Wii U Eshop : liste des jeux prête (%d)",
        "The Wii U Eshop: Spieleliste bereit (%d)",
        "The Wii U Eshop: elenco giochi pronto (%d)",
        "The Wii U Eshop: lista de jogos pronta (%d)",
        "The Wii U Eshop: spellijst gereed (%d)",
        "The Wii U Eshop: ソフト一覧の準備完了 (%d)"
    },
    [STR_NOTE_LIST_FAIL] = {
        "The Wii U Eshop: no se pudo leer la lista de juegos",
        "The Wii U Eshop: could not read game list",
        "The Wii U Eshop : impossible de lire la liste des jeux",
        "The Wii U Eshop: Spieleliste konnte nicht gelesen werden",
        "The Wii U Eshop: impossibile leggere l'elenco giochi",
        "The Wii U Eshop: não foi possível ler a lista de jogos",
        "The Wii U Eshop: kan spellijst niet lezen",
        "The Wii U Eshop: ソフト一覧を読み込めませんでした"
    }
};

const char *tr(StrKey key) {
    if (key < 0 || key >= STR_COUNT) return "";
    int l = current_lang_idx();
    const char *s = STRINGS[key][l];
    return (s && s[0]) ? s : STRINGS[key][LANG_EN];
}
