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
        "Activar The Wii U eShop",
        "Enable The Wii U eShop",
        "Activer The Wii U eShop",
        "The Wii U eShop aktivieren",
        "Attiva The Wii U eShop",
        "Ativar The Wii U eShop",
        "The Wii U eShop inschakelen",
        "The Wii U eShopを有効にする"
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
        "The Wii U eShop v1.0.0 - tienda integrada: descargas NUS sin servidor",
        "The Wii U eShop v1.0.0 - built-in store: NUS downloads, no server",
        "The Wii U eShop v1.0.0 - boutique intégrée : téléchargements NUS sans serveur",
        "The Wii U eShop v1.0.0 - eingebauter Shop: NUS-Downloads ohne Server",
        "The Wii U eShop v1.0.0 - negozio integrato: download NUS senza server",
        "The Wii U eShop v1.0.0 - loja integrada: transferências NUS sem servidor",
        "The Wii U eShop v1.0.0 - ingebouwde winkel: NUS-downloads zonder server",
        "The Wii U eShop v1.0.0 - 内蔵ショップ：サーバー不要のNUSダウンロード"
    },
    [STR_NOTE_ASSETS_READY] = {
        "The Wii U eShop: aspecto original de la eShop listo",
        "The Wii U eShop: original eShop look ready",
        "The Wii U eShop : apparence originale de l'eShop prête",
        "The Wii U eShop: originales eShop-Design bereit",
        "The Wii U eShop: aspetto originale dell'eShop pronto",
        "The Wii U eShop: visual original da eShop pronto",
        "The Wii U eShop: originele eShop-stijl gereed",
        "The Wii U eShop: 元のeShopのデザイン準備完了"
    },
    [STR_NOTE_STORE_READY] = {
        "The Wii U eShop: archivos de la tienda listos",
        "The Wii U eShop: store files ready",
        "The Wii U eShop : fichiers du magasin prêts",
        "The Wii U eShop: Store-Dateien bereit",
        "The Wii U eShop: file del negozio pronti",
        "The Wii U eShop: ficheiros da loja prontos",
        "The Wii U eShop: winkelbestanden gereed",
        "The Wii U eShop: ストアのファイル準備完了"
    },
    [STR_NOTE_STORE_START] = {
        "The Wii U eShop: preparando la tienda. Permanece en el menú de Wii U.",
        "The Wii U eShop: setting up the store. Stay on the Wii U Menu.",
        "The Wii U eShop : préparation du magasin. Restez sur le menu Wii U.",
        "The Wii U eShop: Shop wird vorbereitet. Bleiben Sie im Wii U-Menü.",
        "The Wii U eShop: preparazione del negozio. Resta nel menu Wii U.",
        "The Wii U eShop: a preparar a loja. Fique no menu da Wii U.",
        "The Wii U eShop: winkel wordt voorbereid. Blijf in het Wii U-menu.",
        "The Wii U eShop: ストアを準備中です。Wii Uメニューのままにしてください。"
    },
    [STR_NOTE_STORE_DOWNLOAD] = {
        "The Wii U eShop: descargando archivos %u%%",
        "The Wii U eShop: downloading files %u%%",
        "The Wii U eShop : téléchargement des fichiers %u%%",
        "The Wii U eShop: Dateien werden heruntergeladen %u%%",
        "The Wii U eShop: scaricamento file %u%%",
        "The Wii U eShop: a transferir ficheiros %u%%",
        "The Wii U eShop: bestanden downloaden %u%%",
        "The Wii U eShop: ファイルをダウンロード中 %u%%"
    },
    [STR_NOTE_STORE_PROGRESS] = {
        "The Wii U eShop: tienda %u%%, quedan unos %u min",
        "The Wii U eShop: store setup %u%%, about %u min left",
        "The Wii U eShop : magasin %u%%, encore %u min environ",
        "The Wii U eShop: Shop %u%%, noch ca. %u Min.",
        "The Wii U eShop: negozio %u%%, mancano circa %u min",
        "The Wii U eShop: loja %u%%, faltam cerca de %u min",
        "The Wii U eShop: winkel %u%%, nog circa %u min",
        "The Wii U eShop: ストア準備 %u%%、残り約%u分"
    },
    [STR_NOTE_STORE_CHECK] = {
        "The Wii U eShop: comprobando la descarga %u%%",
        "The Wii U eShop: checking download %u%%",
        "The Wii U eShop : vérification du téléchargement %u%%",
        "The Wii U eShop: Download wird geprüft %u%%",
        "The Wii U eShop: controllo del download %u%%",
        "The Wii U eShop: a verificar a transferência %u%%",
        "The Wii U eShop: download wordt gecontroleerd %u%%",
        "The Wii U eShop: ダウンロードを確認中 %u%%"
    },
    [STR_NOTE_STORE_FINISH] = {
        "The Wii U eShop: terminando la preparación de la tienda...",
        "The Wii U eShop: finishing store setup...",
        "The Wii U eShop : fin de la préparation du magasin...",
        "The Wii U eShop: Shop-Einrichtung wird abgeschlossen...",
        "The Wii U eShop: completamento della preparazione...",
        "The Wii U eShop: a concluir a preparação da loja...",
        "The Wii U eShop: winkelvoorbereiding wordt afgerond...",
        "The Wii U eShop: ストアの準備を仕上げています..."
    },
    [STR_NOTE_STORE_PAUSED] = {
        "The Wii U eShop: preparación en pausa al %u%%, quedan unos %u min. Vuelve al menú de Wii U.",
        "The Wii U eShop: setup paused at %u%%, about %u min left. Return to the Wii U Menu.",
        "The Wii U eShop : préparation en pause à %u%%, encore %u min environ. Revenez au menu Wii U.",
        "The Wii U eShop: Einrichtung pausiert bei %u%%, noch ca. %u Min. Kehren Sie ins Wii U-Menü zurück.",
        "The Wii U eShop: preparazione in pausa al %u%%, mancano circa %u min. Torna al menu Wii U.",
        "The Wii U eShop: preparação em pausa a %u%%, faltam cerca de %u min. Volte ao menu da Wii U.",
        "The Wii U eShop: voorbereiding gepauzeerd op %u%%, nog circa %u min. Ga terug naar het Wii U-menu.",
        "The Wii U eShop: 準備を%u%%で一時停止中、残り約%u分。Wii Uメニューに戻ってください。"
    },
    [STR_NOTE_STORE_PAUSED_PLAIN] = {
        "The Wii U eShop: preparación en pausa. Vuelve al menú de Wii U para terminar.",
        "The Wii U eShop: setup paused. Return to the Wii U Menu to finish.",
        "The Wii U eShop : préparation en pause. Revenez au menu Wii U pour finir.",
        "The Wii U eShop: Einrichtung pausiert. Kehren Sie zum Fertigstellen ins Wii U-Menü zurück.",
        "The Wii U eShop: preparazione in pausa. Torna al menu Wii U per finire.",
        "The Wii U eShop: preparação em pausa. Volte ao menu da Wii U para concluir.",
        "The Wii U eShop: voorbereiding gepauzeerd. Ga terug naar het Wii U-menu om verder te gaan.",
        "The Wii U eShop: 準備を一時停止中です。続けるにはWii Uメニューに戻ってください。"
    },
    [STR_NOTE_STORE_PAUSED_CHECK] = {
        "The Wii U eShop: preparación en pausa al comprobar la descarga (%u%%). Vuelve al menú de Wii U.",
        "The Wii U eShop: setup paused while checking the download (%u%%). Return to the Wii U Menu.",
        "The Wii U eShop : préparation en pause pendant la vérification du téléchargement (%u%%). Revenez au menu Wii U.",
        "The Wii U eShop: Einrichtung pausiert beim Prüfen des Downloads (%u%%). Kehren Sie ins Wii U-Menü zurück.",
        "The Wii U eShop: preparazione in pausa durante il controllo del download (%u%%). Torna al menu Wii U.",
        "The Wii U eShop: preparação em pausa ao verificar a transferência (%u%%). Volte ao menu da Wii U.",
        "The Wii U eShop: voorbereiding gepauzeerd bij het controleren van de download (%u%%). Ga terug naar het Wii U-menu.",
        "The Wii U eShop: ダウンロード確認中に準備を一時停止しました（%u%%）。Wii Uメニューに戻ってください。"
    },
    [STR_NOTE_STORE_FAILED] = {
        "The Wii U eShop: falló la preparación. Comprueba Internet y el espacio en la SD. Reintentando.",
        "The Wii U eShop: setup failed. Check Internet and SD space. Retrying.",
        "The Wii U eShop : échec de la préparation. Vérifiez Internet et l'espace SD. Nouvel essai.",
        "The Wii U eShop: Einrichtung fehlgeschlagen. Internet und SD-Speicher prüfen. Neuer Versuch.",
        "The Wii U eShop: preparazione non riuscita. Controlla Internet e lo spazio SD. Riprovo.",
        "The Wii U eShop: preparação falhou. Verifique a Internet e o espaço no SD. A tentar de novo.",
        "The Wii U eShop: voorbereiding mislukt. Controleer internet en SD-ruimte. Opnieuw proberen.",
        "The Wii U eShop: 準備に失敗しました。インターネットとSDの空き容量を確認してください。再試行します。"
    },
    [STR_NOTE_STORE_ART_START] = {
        "The Wii U eShop: tienda lista. Descargando arte adicional en segundo plano.",
        "The Wii U eShop: store ready. Getting extra artwork in the background.",
        "The Wii U eShop : magasin prêt. Téléchargement des illustrations supplémentaires en arrière-plan.",
        "The Wii U eShop: Shop bereit. Zusätzliche Bilder werden im Hintergrund geladen.",
        "The Wii U eShop: negozio pronto. Scaricamento delle immagini aggiuntive in background.",
        "The Wii U eShop: loja pronta. A transferir arte adicional em segundo plano.",
        "The Wii U eShop: winkel gereed. Extra afbeeldingen worden op de achtergrond gedownload.",
        "The Wii U eShop: ストア準備完了。追加の画像をバックグラウンドで取得中です。"
    },
    [STR_NOTE_STORE_ART_DOWNLOAD] = {
        "The Wii U eShop: descargando arte adicional %u%%",
        "The Wii U eShop: downloading extra artwork %u%%",
        "The Wii U eShop : téléchargement des illustrations supplémentaires %u%%",
        "The Wii U eShop: zusätzliche Bilder werden geladen %u%%",
        "The Wii U eShop: scaricamento immagini aggiuntive %u%%",
        "The Wii U eShop: a transferir arte adicional %u%%",
        "The Wii U eShop: extra afbeeldingen downloaden %u%%",
        "The Wii U eShop: 追加画像をダウンロード中 %u%%"
    },
    [STR_NOTE_STORE_ART_PROGRESS] = {
        "The Wii U eShop: arte adicional %u%%, quedan unos %u min",
        "The Wii U eShop: extra artwork %u%%, about %u min left",
        "The Wii U eShop : illustrations supplémentaires %u%%, encore %u min environ",
        "The Wii U eShop: zusätzliche Bilder %u%%, noch ca. %u Min.",
        "The Wii U eShop: immagini aggiuntive %u%%, mancano circa %u min",
        "The Wii U eShop: arte adicional %u%%, faltam cerca de %u min",
        "The Wii U eShop: extra afbeeldingen %u%%, nog circa %u min",
        "The Wii U eShop: 追加画像 %u%%、残り約%u分"
    },
    [STR_NOTE_STORE_ART_CHECK] = {
        "The Wii U eShop: comprobando arte adicional %u%%",
        "The Wii U eShop: checking extra artwork %u%%",
        "The Wii U eShop : vérification des illustrations supplémentaires %u%%",
        "The Wii U eShop: zusätzliche Bilder werden geprüft %u%%",
        "The Wii U eShop: controllo immagini aggiuntive %u%%",
        "The Wii U eShop: a verificar arte adicional %u%%",
        "The Wii U eShop: extra afbeeldingen controleren %u%%",
        "The Wii U eShop: 追加画像を確認中 %u%%"
    },
    [STR_NOTE_STORE_ART_READY] = {
        "The Wii U eShop: arte adicional listo",
        "The Wii U eShop: extra artwork ready",
        "The Wii U eShop : illustrations supplémentaires prêtes",
        "The Wii U eShop: zusätzliche Bilder bereit",
        "The Wii U eShop: immagini aggiuntive pronte",
        "The Wii U eShop: arte adicional pronta",
        "The Wii U eShop: extra afbeeldingen gereed",
        "The Wii U eShop: 追加画像の準備完了"
    },
    [STR_NOTE_STORE_ART_RETRY] = {
        "The Wii U eShop: falló el arte adicional. La tienda funciona. Reintentando.",
        "The Wii U eShop: extra artwork failed. The store works. Retrying.",
        "The Wii U eShop : échec des illustrations supplémentaires. Le magasin fonctionne. Nouvel essai.",
        "The Wii U eShop: zusätzliche Bilder fehlgeschlagen. Der Shop funktioniert. Neuer Versuch.",
        "The Wii U eShop: immagini aggiuntive non riuscite. Il negozio funziona. Riprovo.",
        "The Wii U eShop: arte adicional falhou. A loja funciona. A tentar de novo.",
        "The Wii U eShop: extra afbeeldingen mislukt. De winkel werkt. Opnieuw proberen.",
        "The Wii U eShop: 追加画像の取得に失敗しました。ストアは利用できます。再試行します。"
    },
    [STR_NOTE_PREPARE] = {
        "The Wii U eShop: preparando la lista de juegos...",
        "The Wii U eShop: preparing game list...",
        "The Wii U eShop : préparation de la liste des jeux...",
        "The Wii U eShop: Spieleliste wird vorbereitet...",
        "The Wii U eShop: preparazione elenco giochi...",
        "The Wii U eShop: preparando a lista de jogos...",
        "The Wii U eShop: spellijst voorbereiden...",
        "The Wii U eShop: ソフト一覧を準備中..."
    },
    [STR_NOTE_READ_ERR] = {
        "The Wii U eShop: error al leer los juegos",
        "The Wii U eShop: error reading games",
        "The Wii U eShop : erreur de lecture des jeux",
        "The Wii U eShop: Fehler beim Lesen der Spiele",
        "The Wii U eShop: errore nella lettura dei giochi",
        "The Wii U eShop: erro ao ler os jogos",
        "The Wii U eShop: fout bij het lezen van spellen",
        "The Wii U eShop: ソフトの読み込みエラー"
    },
    [STR_NOTE_READING] = {
        "The Wii U eShop: leyendo juegos %u/%u",
        "The Wii U eShop: reading games %u/%u",
        "The Wii U eShop : lecture des jeux %u/%u",
        "The Wii U eShop: lese Spiele %u/%u",
        "The Wii U eShop: lettura giochi %u/%u",
        "The Wii U eShop: lendo jogos %u/%u",
        "The Wii U eShop: spellen lezen %u/%u",
        "The Wii U eShop: ソフト読み込み中 %u/%u"
    },
    [STR_NOTE_ICONS] = {
        "The Wii U eShop: copiando iconos %u/%u",
        "The Wii U eShop: copying icons %u/%u",
        "The Wii U eShop : copie des icônes %u/%u",
        "The Wii U eShop: kopiere Symbole %u/%u",
        "The Wii U eShop: copia icone %u/%u",
        "The Wii U eShop: copiando ícones %u/%u",
        "The Wii U eShop: pictogrammen kopiëren %u/%u",
        "The Wii U eShop: アイコンをコピー中 %u/%u"
    },
    [STR_NOTE_SIZES] = {
        "The Wii U eShop: midiendo el tamaño de los juegos %u/%u",
        "The Wii U eShop: measuring game sizes %u/%u",
        "The Wii U eShop : mesure de la taille des jeux %u/%u",
        "The Wii U eShop: messe Spielgrößen %u/%u",
        "The Wii U eShop: calcolo dimensioni giochi %u/%u",
        "The Wii U eShop: medindo o tamanho dos jogos %u/%u",
        "The Wii U eShop: spelgroottes meten %u/%u",
        "The Wii U eShop: ソフト容量を計測中 %u/%u"
    },
    [STR_NOTE_LIST_READY] = {
        "The Wii U eShop: lista de juegos lista (%d)",
        "The Wii U eShop: game list ready (%d)",
        "The Wii U eShop : liste des jeux prête (%d)",
        "The Wii U eShop: Spieleliste bereit (%d)",
        "The Wii U eShop: elenco giochi pronto (%d)",
        "The Wii U eShop: lista de jogos pronta (%d)",
        "The Wii U eShop: spellijst gereed (%d)",
        "The Wii U eShop: ソフト一覧の準備完了 (%d)"
    },
    [STR_NOTE_LIST_FAIL] = {
        "The Wii U eShop: no se pudo leer la lista de juegos",
        "The Wii U eShop: could not read game list",
        "The Wii U eShop : impossible de lire la liste des jeux",
        "The Wii U eShop: Spieleliste konnte nicht gelesen werden",
        "The Wii U eShop: impossibile leggere l'elenco giochi",
        "The Wii U eShop: não foi possível ler a lista de jogos",
        "The Wii U eShop: kan spellijst niet lezen",
        "The Wii U eShop: ソフト一覧を読み込めませんでした"
    }
};

const char *tr(StrKey key) {
    if (key < 0 || key >= STR_COUNT) return "";
    int l = current_lang_idx();
    const char *s = STRINGS[key][l];
    return (s && s[0]) ? s : STRINGS[key][LANG_EN];
}
