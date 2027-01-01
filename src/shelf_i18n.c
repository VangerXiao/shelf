/* R1 Shelf Multi-Language i18n Engine (Sonix 8-language core + external .lang packs)
 * - Active languages: zh-CN, zh-TW, en, ja, ko, fr, de, ru
 * - O(1) FNV-1a open-addressed hash table rebuilt on language switch (< 0.1 ms)
 * - Optional override/extension file: <SHELF_ROOT>/assets/lang/<code>.lang (UTF-8 key=value)
 */
#define _GNU_SOURCE
#include "shelf_i18n.h"
#include "shelf.h"
#include "shelf_ui_config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    L_ZH_CN = 0,
    L_ZH_TW,
    L_EN,
    L_JA,
    L_KO,
    L_FR,
    L_DE,
    L_RU,
    L_COUNT,
};

static const shelf_lang_info_t g_langs[L_COUNT] = {
    { "zh-CN", "简体中文",   "简体中文" },
    { "zh-TW", "繁體中文",   "繁体中文" },
    { "en",    "English",    "英语"     },
    { "ja",    "日本語",     "日语"     },
    { "ko",    "한국어",     "韩语"     },
    { "fr",    "Français",   "法语"     },
    { "de",    "Deutsch",    "德语"     },
    { "ru",    "Русский",    "俄语"     },
};

typedef struct {
    const char * s[L_COUNT];
} tr_row_t;

/* Core system dictionary: { zh-CN, zh-TW, en, ja, ko, fr, de, ru } */
static const tr_row_t g_dict[] = {
    /* ---- Desktop & App Names ---- */
    {{"音乐", "音樂", "Music", "音楽", "음악", "Musique", "Musik", "Музыка"}},
    {{"图库", "圖庫", "Photos", "写真", "사진", "Photos", "Fotos", "Фото"}},
    {{"视频", "影片", "Video", "ビデオ", "동영상", "Vidéo", "Video", "Видео"}},
    {{"时钟", "時鐘", "Clock", "時計", "시계", "Horloge", "Uhr", "Часы"}},
    {{"设置", "設定", "Settings", "設定", "설정", "Paramètres", "Einstellungen", "Настройки"}},
    {{"文件", "檔案", "Files", "ファイル", "파일", "Fichiers", "Dateien", "Файлы"}},
    {{"计算器", "計算機", "Calculator", "電卓", "계산기", "Calculatrice", "Rechner", "Калькулятор"}},
    {{"记事", "記事", "Notes", "メモ", "메모", "Notes", "Notizen", "Заметки"}},
    {{"应用市场", "應用商店", "App Store", "アプリストア", "앱 스토어", "Boutique", "App Store", "Магазин"}},
    {{"网易云音乐", "網易雲音樂", "NetEase Music", "NetEase Music", "NetEase Music", "NetEase Music", "NetEase Music", "NetEase Music"}},
    {{"完成", "完成", "Done", "完了", "완료", "Terminé", "Fertig", "Готово"}},
    {{"取消", "取消", "Cancel", "キャンセル", "취소", "Annuler", "Abbrechen", "Отмена"}},
    {{"确定", "確定", "OK", "OK", "확인", "OK", "OK", "ОК"}},
    {{"关闭", "關閉", "Off", "オフ", "꺼짐", "Désactivé", "Aus", "Выкл"}},
    {{"保存", "儲存", "Save", "保存", "저장", "Enregistrer", "Speichern", "Сохранить"}},
    {{"删除", "刪除", "Delete", "削除", "삭제", "Supprimer", "Löschen", "Удалить"}},
    {{"清空", "清空", "Clear", "クリア", "지우기", "Effacer", "Leeren", "Очистить"}},
    {{"刷新", "重新整理", "Refresh", "更新", "새로고침", "Actualiser", "Aktualisieren", "Обновить"}},
    {{"返回", "返回", "Back", "戻る", "뒤로", "Retour", "Zurück", "Назад"}},
    {{"退出", "退出", "Exit", "終了", "나가기", "Quitter", "Beenden", "Выход"}},
    {{"正在退出…", "正在退出…", "Exiting…", "終了中…", "종료 중…", "Fermeture…", "Beenden…", "Выход…"}},
    {{"开启", "開啟", "On", "オン", "켜짐", "Activé", "Ein", "Вкл"}},
    {{"已开启", "已開啟", "Enabled", "有効", "켜짐", "Activé", "Aktiviert", "Включено"}},
    {{"未开启", "未開啟", "Off", "オフ", "꺼짐", "Désactivé", "Aus", "Выкл"}},
    {{"已连接", "已連線", "Connected", "接続済み", "연결됨", "Connecté", "Verbunden", "Подключено"}},
    {{"未连接", "未連線", "Disconnected", "未接続", "연결 안 됨", "Déconnecté", "Getrennt", "Отключено"}},
    {{"生效中", "生效中", "Active", "有効", "사용 중", "Actif", "Aktiv", "Активно"}},
    {{"当前", "目前", "Current", "現在", "현재", "Actuel", "Aktuell", "Текущий"}},
    {{"使用中", "使用中", "In Use", "使用中", "사용 중", "Utilisé", "Aktiv", "Активно"}},
    {{"添加小组件", "新增小工具", "Add Widget", "ウィジェット追加", "위젯 추가", "Ajouter widget", "Widget hinzufügen", "Добавить виджет"}},
    {{"空白桌面页", "空白桌面頁", "Empty Page", "空のページ", "빈 페이지", "Page vide", "Leere Seite", "Пустая страница"}},
    {{"点击右上角 × 可删除此空白页", "點擊右上角 × 可刪除此空白頁", "Tap × at top-right to remove", "右上の × でページを削除", "우측 상단 × 로 삭제", "Appuyez sur × pour supprimer", "Zum Löschen × tippen", "Нажмите × для удаления"}},
    {{"已移除小组件", "已移除小工具", "Widget removed", "ウィジェットを削除", "위젯 제거됨", "Widget supprimé", "Widget entfernt", "Виджет удалён"}},
    {{"最近爱听的艺人", "最近常聽的藝人", "Top Artist", "お気に入りアーティスト", "자주 들은 아티스트", "Artiste favori", "Top-Künstler", "Любимый артист"}},
    {{"随机专辑", "隨機專輯", "Random Album", "ランダムアルバム", "랜덤 앨범", "Album aléatoire", "Zufallsalbum", "Случайный альбом"}},
    {{"随机歌曲", "隨機歌曲", "Random Track", "ランダム曲", "랜덤 곡", "Titre aléatoire", "Zufallstitel", "Случайный трек"}},
    {{"随机照片", "隨機照片", "Random Photo", "ランダム写真", "랜덤 사진", "Photo aléatoire", "Zufallsfoto", "Случайное фото"}},
    {{"正在充电", "正在充電", "Charging", "充電中", "충전 중", "En charge", "Lädt", "Зарядка"}},
    {{"已充满", "已充滿", "Fully Charged", "充電完了", "충전 완료", "Chargé", "Voll geladen", "Заряжено"}},
    {{"已断开电源", "已斷開電源", "Unplugged", "電源切断", "전원 분리됨", "Débranché", "Getrennt", "Отключено"}},
    {{"USB 存储已挂载", "USB 儲存已掛載", "USB Storage Mounted", "USB ストレージ接続", "USB 저장소 연결됨", "Stockage USB monté", "USB-Speicher verbunden", "USB-накопитель подключён"}},
    {{"USB 存储已移除", "USB 儲存已移除", "USB Storage Removed", "USB ストレージ解除", "USB 저장소 분리됨", "Stockage USB retiré", "USB-Speicher entfernt", "USB-накопитель извлечён"}},

    /* ---- Settings Root & Sections ---- */
    {{"搜索设置项", "搜尋設定項目", "Search settings", "設定を検索", "설정 검색", "Rechercher…", "Einstellungen suchen", "Поиск настроек"}},
    {{"没有匹配的设置项", "沒有符合的設定項目", "No matching settings", "一致する設定がありません", "일치하는 설정 없음", "Aucun résultat", "Keine Treffer", "Ничего не найдено"}},
    {{"WLAN", "WLAN", "Wi-Fi", "Wi-Fi", "Wi-Fi", "Wi-Fi", "WLAN", "Wi-Fi"}},
    {{"无线网络", "無線網路", "Wi-Fi", "Wi-Fi", "Wi-Fi", "Wi-Fi", "WLAN", "Wi-Fi"}},
    {{"WLAN 设置", "WLAN 設定", "Wi-Fi Settings", "Wi-Fi 設定", "Wi-Fi 설정", "Paramètres Wi-Fi", "WLAN-Einstellungen", "Настройки Wi-Fi"}},
    {{"蓝牙", "藍牙", "Bluetooth", "Bluetooth", "블루투스", "Bluetooth", "Bluetooth", "Bluetooth"}},
    {{"蓝牙 DAC", "藍牙 DAC", "Bluetooth DAC", "Bluetooth DAC", "블루투스 DAC", "DAC Bluetooth", "Bluetooth-DAC", "Bluetooth ЦАП"}},
    {{"更多连接", "更多連線", "More Connections", "その他の接続", "기타 연결", "Autres connexions", "Weitere Verbindungen", "Другие подключения"}},
    {{"无线投送", "無線投送", "Wireless Casting", "ワイヤレス受信", "무선 수신", "Diffusion sans fil", "Drahtlos-Empfang", "Беспроводной приём"}},
    {{"AirPlay 接收", "AirPlay 接收", "AirPlay Receiver", "AirPlay 受信", "AirPlay 수신", "Récepteur AirPlay", "AirPlay-Empfänger", "Приёмник AirPlay"}},
    {{"DLNA 接收", "DLNA 接收", "DLNA Receiver", "DLNA 受信", "DLNA 수신", "Récepteur DLNA", "DLNA-Empfänger", "Приёмник DLNA"}},
    {{"声音与播放", "聲音與播放", "Sound & Playback", "サウンドと再生", "사운드 및 재생", "Son et lecture", "Ton & Wiedergabe", "Звук и воспроизведение"}},
    {{"音效与调音", "音效與調音", "Audio & EQ", "オーディオと EQ", "오디오 및 EQ", "Audio & EQ", "Audio & EQ", "Аудио и EQ"}},
    {{"曲库与数据库", "曲庫與資料庫", "Music Library", "音楽ライブラリ", "음악 라이브러리", "Bibliothèque", "Musikbibliothek", "Медиатека"}},
    {{"数据库", "資料庫", "Database", "データベース", "데이터베이스", "Base de données", "Datenbank", "База данных"}},
    {{"显示和亮度", "顯示與亮度", "Display & Brightness", "画面と明るさ", "디스플레이 및 밝기", "Affichage", "Anzeige & Helligkeit", "Экран и яркость"}},
    {{"个性化", "個人化", "Personalize", "カスタマイズ", "개인 설정", "Personnaliser", "Personalisieren", "Оформление"}},
    {{"按键设置", "按鍵設定", "Buttons", "ボタン設定", "버튼 설정", "Boutons", "Tasten", "Кнопки"}},
    {{"USB 行为", "USB 行為", "USB Preferences", "USB 設定", "USB 설정", "USB", "USB-Verhalten", "Настройки USB"}},
    {{"日期与时间", "日期與時間", "Date & Time", "日付と時刻", "날짜 및 시간", "Date et heure", "Datum & Uhrzeit", "Дата и время"}},
    {{"语言", "語言", "Language", "言語", "언어", "Langue", "Sprache", "Язык"}},
    {{"系统语言", "系統語言", "System Language", "システム言語", "시스템 언어", "Langue du système", "Systemsprache", "Язык системы"}},
    {{"数据持久化", "資料持久化", "Storage & Cache", "キャッシュ管理", "캐시 관리", "Stockage & cache", "Cache & Speicher", "Кэш и данные"}},
    {{"应用与服务", "應用與服務", "Apps & Services", "アプリとサービス", "앱 및 서비스", "Applications & services", "Apps & Dienste", "Приложения и службы"}},
    {{"管理应用、权限与缓存", "管理應用、權限與快取", "Apps, permissions & cache", "アプリ・権限・キャッシュ管理", "앱, 권한 및 캐시 관리", "Apps, permissions et cache", "Apps, Rechte & Cache", "Приложения, права и кэш"}},
    {{"第三方应用", "第三方應用", "Third-Party Apps", "サードパーティアプリ", "서드파티 앱", "Applications tierces", "Drittanbieter-Apps", "Сторонние приложения"}},
    {{"系统应用", "系統應用", "System Apps", "システムアプリ", "시스템 앱", "Applications système", "System-Apps", "Системные приложения"}},
    {{"轻应用", "輕應用", "Mini-App", "ミニアプリ", "미니앱", "Mini-app", "Mini-App", "Мини-приложение"}},
    {{"原生应用", "原生應用", "Native App", "ネイティブアプリ", "네이티브 앱", "App native", "Native App", "Нативное приложение"}},
    {{"运行中", "執行中", "Running", "実行中", "실행 중", "En cours", "Aktiv", "Запущено"}},
    {{"未运行", "未執行", "Stopped", "停止中", "중지됨", "Arrêté", "Gestoppt", "Остановлено"}},
    {{"强行停止", "強行停止", "Force Stop", "強制停止", "강제 중지", "Forcer l'arrêt", "Beenden erzwingen", "Остановить"}},
    {{"已强行停止", "已強行停止", "App stopped", "アプリを停止しました", "앱이 중지되었습니다", "Application arrêtée", "App beendet", "Приложение остановлено"}},
    {{"卸载应用", "卸載應用", "Uninstall", "アンインストール", "제거", "Désinstaller", "Deinstallieren", "Удалить"}},
    {{"确认卸载", "確認卸載", "Uninstall", "削除する", "제거 확인", "Confirmer", "Deinstallieren", "Удалить"}},
    {{"将移除该应用本体及其注册的小组件、控制块与通知权限。", "將移除該應用本體及其註冊的小元件、控制塊與通知權限。", "Removes this app along with its widgets, Control Center tiles, and permissions.", "このアプリと登録済みのウィジェット・コントロールタイル・権限を削除します。", "이 앱과 등록된 위젯, 제어 센터 타일 및 권한이 삭제됩니다.", "Supprime cette app ainsi que ses widgets, tuiles et autorisations.", "Entfernt diese App samt Widgets, Kontrollzentrum-Kacheln und Rechten.", "Удалит приложение вместе с виджетами, плитками и разрешениями."}},
    {{"通知与提示", "通知與提示", "Notifications & Toasts", "通知とポップアップ", "알림 및 토스트", "Notifications & alertes", "Benachrichtigungen", "Уведомления и подсказки"}},
    {{"横幅通知", "橫幅通知", "Banner Notifications", "バナー通知", "배너 알림", "Bannières de notification", "Banner-Benachrichtigungen", "Баннерные уведомления"}},
    {{"气泡提示", "氣泡提示", "Toast Popups", "トースト表示", "토스트 알림", "Bulles d'info", "Toast-Hinweise", "Всплывающие подсказки"}},
    {{"系统扩展", "系統擴充", "System Extensions", "システム拡張", "시스템 확장", "Extensions système", "Systemerweiterungen", "Системные расширения"}},
    {{"小组件与控制块", "小元件與控制塊", "Widgets & Quick Tiles", "ウィジェット・クイックタイル", "위젯 및 빠른 타일", "Widgets & tuiles rapides", "Widgets & Kacheln", "Виджеты и плитки"}},
    {{"桌面小组件", "桌面小元件", "Widgets", "ウィジェット", "위젯", "Widgets", "Widgets", "Виджеты"}},
    {{"控制中心块", "控制中心塊", "Quick Tiles", "コントロールタイル", "제어 타일", "Tuiles", "Kacheln", "Плитки"}},
    {{"清除扩展", "清除擴充", "Clear", "クリア", "초기화", "Effacer", "Löschen", "Очистить"}},
    {{"已清除扩展组件", "已清除擴充元件", "Extensions cleared", "拡張を削除しました", "확장이 제거되었습니다", "Extensions effacées", "Erweiterungen gelöscht", "Расширения очищены"}},
    {{"存储与缓存", "儲存與快取", "Storage & Cache", "ストレージとキャッシュ", "저장소 및 캐시", "Stockage et cache", "Speicher & Cache", "Хранилище и кэш"}},
    {{"%d 项缓存", "%d 項快取", "%d caches", "キャッシュ %d 件", "캐시 %d개", "%d caches", "%d Caches", "Кэш: %d"}},
    {{"缓存已清空", "快取已清空", "Cache cleared", "キャッシュを削除しました", "캐시가 삭제되었습니다", "Cache vidé", "Cache geleert", "Кэш очищен"}},
    {{"专辑封面磁盘缓存", "專輯封面磁碟快取", "Album Art Disk Cache", "アルバムアートキャッシュ", "앨범 아트 디스크 캐시", "Cache disque des pochettes", "Albumcover-Cache", "Дисковый кэш обложек"}},
    {{"预烘焙 76px 与 164px 双级封面包（.pak），实现曲库列表零解码丝滑滚动。清除后会在后台静默重建。", "預烘焙 76px 與 164px 雙級封面包（.pak），實現曲庫列表零解碼絲滑滾動。清除後會在背景靜默重建。", "Pre-baked 76px & 164px RGB565 cover packs (.pak) for zero-decode 60 FPS scrolling. Automatically rebuilds in the background if cleared.", "76px・164px のカバーパック（.pak）を事前生成し、60FPSの滑らかなスクロールを実現します。消去後はバックグラウンドで再構築されます。", "76px 및 164px 커버 팩(.pak)을 미리 생성해 부드러운 스크롤을 제공합니다. 삭제 후 백그라운드에서 자동 재생성됩니다.", "Pochettes précalculées 76px et 164px (.pak) pour un défilement fluide. Reconstruit en arrière-plan après suppression.", "Vorbereitete 76px- & 164px-Cover-Pakete (.pak) für flüssiges Scrollen. Wird nach dem Löschen automatisch neu erstellt.", "Предварительный кэш обложек 76px и 164px (.pak) для плавной прокрутки. После очистки перестраивается в фоне."}},
    {{"缩略图磁盘缓存", "縮圖磁碟快取", "Thumbnail Disk Cache", "サムネイルキャッシュ", "썸네일 디스크 캐시", "Cache disque des miniatures", "Miniaturbild-Cache", "Кэш миниатюр"}},
    {{"启用缩略图缓存", "啟用縮圖快取", "Enable Thumbnail Cache", "サムネイルキャッシュを有効化", "썸네일 캐시 사용", "Activer le cache miniatures", "Miniatur-Cache aktivieren", "Включить кэш миниатюр"}},
    {{"仅在打开图库时按需增量更新索引并缓存 160px RGB565 缩略图，不占用开机扫描时间。", "僅在開啟圖庫時按需增量更新索引並快取 160px RGB565 縮圖，不佔用開機掃描時間。", "Incrementally indexes folders and caches 160px RGB565 thumbnails on open only, with zero boot-time overhead.", "ギャラリーを開いた時のみ差分インデックスと 160px RGB565 サムネイルをキャッシュします。起動時の負荷はありません。", "갤러리를 열 때만 증분 인덱싱과 160px RGB565 썸네일 캐시를 수행하며 부팅 시간에 영향을 주지 않습니다.", "Indexe les dossiers de façon incrémentielle et met en cache des miniatures 160px RGB565 à l'ouverture, sans coût au démarrage.", "Indiziert Ordner inkrementell und speichert 160px-RGB565-Miniaturen nur beim Öffnen, ohne Startzeit-Belastung.", "Инкрементально индексирует папки и кэширует миниатюры 160px RGB565 только при открытии, без задержки загрузки."}},
    {{"视频预览帧缓存", "影片預覽影格快取", "Video Preview Cache", "動画プレビューキャッシュ", "비디오 미리보기 캐시", "Cache d'aperçus vidéo", "Video-Vorschau-Cache", "Кэш превью видео"}},
    {{"启用预览缓存", "啟用預覽快取", "Enable Preview Cache", "プレビューキャッシュを有効化", "미리보기 캐시 사용", "Activer le cache d'aperçus", "Vorschau-Cache aktivieren", "Включить кэш превью"}},
    {{"仅在打开视频时按需提取 320×180 RGB565 预览帧并缓存时长与分辨率，零解码秒显且不占用开机时间。", "僅在開啟影片時按需擷取 320×180 RGB565 預覽影格並快取時長與解析度，零解碼秒顯且不佔用開機時間。", "Extracts 320×180 RGB565 preview frames with duration and resolution on open only, with zero decode on reload and zero boot overhead.", "動画を開いた時のみ 320×180 RGB565 プレビューと再生時間・解像度を保存し、再表示を高速化します。起動時の負荷はありません。", "비디오를 열 때만 320×180 RGB565 미리보기와 재생 시간·해상도를 캐시하여 즉시 표시하며 부팅 시간에 영향을 주지 않습니다.", "Extrait les aperçus 320×180 RGB565 avec durée et résolution à l'ouverture, affichage instantané sans coût au démarrage.", "Extrahiert 320×180-RGB565-Vorschaubilder samt Dauer und Auflösung nur beim Öffnen, sofortige Anzeige ohne Startbelastung.", "Извлекает превью 320×180 RGB565 с длительностью и разрешением при открытии, мгновенный показ без нагрузки на запуск."}},
    {{"开发者选项", "開發人員選項", "Developer Options", "開発者向けオプション", "개발자 옵션", "Options développeur", "Entwickleroptionen", "Для разработчиков"}},

    /* ---- Display & Dark Mode ---- */
    {{"外观", "外觀", "Appearance", "外観", "화면 모드", "Apparence", "Darstellung", "Внешний вид"}},
    {{"深色模式", "深色模式", "Dark Mode", "ダークモード", "다크 모드", "Mode sombre", "Dunkelmodus", "Тёмная тема"}},
    {{"亮度", "亮度", "Brightness", "明るさ", "밝기", "Luminosité", "Helligkeit", "Яркость"}},
    {{"屏幕亮度", "螢幕亮度", "Screen Brightness", "画面の明るさ", "화면 밝기", "Luminosité écran", "Bildschirmhelligkeit", "Яркость экрана"}},
    {{"熄屏", "休眠", "Sleep", "スリープ", "화면 꺼짐", "Mise en veille", "Ruhezustand", "Сон экрана"}},
    {{"屏幕常亮", "螢幕常亮", "Keep Screen On", "画面を常にオン", "화면 항상 켜기", "Écran toujours actif", "Immer eingeschaltet", "Не выключать экран"}},
    {{"熄屏时间", "休眠時間", "Screen Timeout", "自動ロック時間", "자동 꺼짐 시간", "Délai de veille", "Bildschirm-Timeout", "Тайм-аут экрана"}},
    {{"平滑屏幕显示", "平滑螢幕顯示", "Smooth Backlight", "スムーズ調光", "부드러운 화면 전환", "Transition douce", "Sanftes Dimmen", "Плавная подсветка"}},
    {{"平滑熄屏", "平滑熄屏", "Smooth Dim Off", "スムーズ消灯", "부드럽게 끄기", "Extinction douce", "Sanft ausschalten", "Плавное выключение"}},
    {{"二阶熄屏", "二階熄屏", "Two-Stage Dim", "2段階スリープ", "2단계 화면 꺼짐", "Veille 2 étapes", "Zweistufig dimmen", "2-этапное затухание"}},
    {{"平滑亮屏", "平滑亮屏", "Smooth Wake", "スムーズ点灯", "부드럽게 켜기", "Allumage doux", "Sanft einschalten", "Плавное включение"}},

    /* ---- Personalize & More ---- */
    {{"锁屏", "鎖屏", "Lock Screen", "ロック画面", "잠금 화면", "Écran verrouillé", "Sperrbildschirm", "Экран блокировки"}},
    {{"图标包", "圖示包", "Icon Packs", "アイコンパック", "아이콘 팩", "Packs d'icônes", "Icon-Pakete", "Наборы иконок"}},
    {{"控制中心样式", "控制中心樣式", "Control Center Style", "コントロールセンター", "제어 센터 스타일", "Centre de contrôle", "Kontrollzentrum", "Центр управления"}},
    {{"合并式", "合併式", "Merged", "統合型", "통합형", "Combiné", "Kombiniert", "Объединённый"}},
    {{"分离式", "分離式", "Split", "分割型", "분리형", "Séparé", "Getrennt", "Раздельный"}},
    {{"正在播放界面", "正在播放介面", "Now Playing Theme", "再生画面テーマ", "재생 화면 테마", "Thème lecture", "Wiedergabe-Design", "Экран плеера"}},
    {{"歌词", "歌詞", "Lyrics", "歌詞", "가사", "Paroles", "Liedtexte", "Тексты песен"}},
    {{"更多", "更多", "More", "その他", "더보기", "Plus", "Mehr", "Ещё"}},
    {{"桌面", "桌面", "Desktop", "ホーム画面", "홈 화면", "Bureau", "Startbildschirm", "Рабочий стол"}},
    {{"桌面添加不透明效果", "桌面新增模糊效果", "Desktop Wallpaper Blur", "壁紙のぼかし効果", "배경화면 흐림 효과", "Flou du fond d'écran", "Hintergrund-Unschärfe", "Размытие обоев"}},
    {{"背景模糊程度", "背景模糊程度", "Blur Strength", "ぼかし強度", "흐림 강도", "Intensité du flou", "Unschärfegrad", "Сила размытия"}},
    {{"图标", "圖示", "Icons", "アイコン", "아이콘", "Icônes", "Symbole", "Иконки"}},
    {{"隐藏应用名称", "隱藏應用名稱", "Hide App Names", "アプリ名を非表示", "앱 이름 숨기기", "Masquer noms d'apps", "App-Namen ausblenden", "Скрыть названия"}},
    {{"桌面模糊 / 隐藏应用名称", "桌面模糊 / 隱藏應用名稱", "Blur / Hide Labels", "ぼかし / 名前非表示", "흐림 / 이름 숨기기", "Flou / Noms cachés", "Unschärfe / Namen", "Размытие / Имена"}},

    /* ---- Sound, Audio & EQ ---- */
    {{"音量", "音量", "Volume", "音量", "볼륨", "Volume", "Lautstärke", "Громкость"}},
    {{"最大音量限制", "最大音量限制", "Max Volume Limit", "最大音量制限", "최대 볼륨 제한", "Volume maximum", "Maximale Lautstärke", "Макс. громкость"}},
    {{"开机固定音量", "開機固定音量", "Fixed Boot Volume", "起動時固定音量", "부팅 고정 볼륨", "Volume au démarrage", "Startlautstärke", "Громкость при старте"}},
    {{"按键", "按鍵", "Buttons", "ボタン", "버튼", "Boutons", "Tasten", "Кнопки"}},
    {{"增益模式", "增益模式", "Gain Mode", "ゲイン設定", "게인 모드", "Mode de gain", "Verstärkung", "Усиление"}},
    {{"输出设备", "輸出裝置", "Output Device", "出力デバイス", "출력 장치", "Sortie audio", "Ausgabegerät", "Устройство вывода"}},
    {{"回放增益", "回放增益", "ReplayGain", "リプレイゲイン", "리플레이 게인", "ReplayGain", "ReplayGain", "ReplayGain"}},
    {{"均衡与音色", "均衡與音色", "Tone & Equalizer", "トーン・イコライザー", "톤 및 이퀄라이저", "Égaliseur & ton", "Klang & Equalizer", "Тон и эквалайзер"}},
    {{"均衡器", "均衡器", "Equalizer", "イコライザー", "이퀄라이저", "Égaliseur", "Equalizer", "Эквалайзер"}},
    {{"参数均衡 (PEQ)", "參數均衡 (PEQ)", "Parametric EQ (PEQ)", "パラメトリック EQ", "파라메트릭 EQ", "EQ paramétrique", "Parametrischer EQ", "Параметрич. EQ"}},
    {{"均衡器、参数均衡与 MSEB 同一时间仅生效一项。", "均衡器、參數均衡與 MSEB 同一時間僅生效一項。", "Only one of Equalizer, PEQ, or MSEB is active at a time.", "EQ・PEQ・MSEB は同時に1つのみ有効になります。", "EQ, PEQ, MSEB 중 하나만 동시에 적용됩니다.", "Un seul mode EQ, PEQ ou MSEB actif à la fois.", "Nur EQ, PEQ oder MSEB gleichzeitig aktiv.", "Одновременно активен только один: EQ, PEQ или MSEB."}},
    {{"声场与听感增强", "聲場與聽感增強", "Soundstage & DSP", "音場・エフェクト", "음장 및 효과", "Effets audio", "Klangverbesserung", "Эффекты DSP"}},
    {{"交叉馈送", "交叉饋送", "Crossfeed", "クロスフィード", "크로스피드", "Crossfeed", "Crossfeed", "Кроссфид"}},
    {{"立体声宽度", "立體聲寬度", "Stereo Width", "ステレオ幅", "스테레오 너비", "Largeur stéréo", "Stereobreite", "Ширина стерео"}},
    {{"哈斯环绕", "哈斯環繞", "Haas Surround", "ハースサラウンド", "하스 서라운드", "Effet Haas", "Haas-Surround", "Эффект Хааса"}},
    {{"感知型低音增强", "感知型低音增強", "Bass Boost", "低音ブースト", "저음 강화", "Renfort basses", "Bass-Boost", "Усиление баса"}},
    {{"声学抗疲劳", "聲學抗疲勞", "Anti-Fatigue", "聴覚疲労軽減", "청취 피로 감소", "Anti-fatigue", "Hörkomfort", "Антиусталость"}},
    {{"淡入淡出", "淡入淡出", "Fade In / Out", "フェード", "페이드", "Fondu audio", "Ein-/Ausblenden", "Плавное затухание"}},

    /* ---- USB & Storage & Dev ---- */
    {{"USB 声卡", "USB 音效卡", "USB Audio DAC", "USB DAC", "USB 오디오 DAC", "DAC audio USB", "USB-Audio-DAC", "USB ЦАП"}},
    {{"USB 声卡采样率", "USB 音效卡取樣率", "USB DAC Sample Rate", "USB DAC サンプリング", "USB DAC 샘플레이트", "Fréquence DAC USB", "USB-DAC Abtastrate", "Частота USB ЦАП"}},
    {{"MTP 文件传输", "MTP 檔案傳輸", "MTP File Transfer", "MTP ファイル転送", "MTP 파일 전송", "Transfert MTP", "MTP-Dateiübertragung", "Передача MTP"}},
    {{"USB OTG 存储", "USB OTG 儲存", "USB OTG Storage", "USB OTG ストレージ", "USB OTG 저장소", "Stockage USB OTG", "USB-OTG-Speicher", "USB OTG память"}},
    {{"大容量存储", "大容量儲存", "Mass Storage", "マスストレージ", "대용량 저장소", "Stockage de masse", "Massenspeicher", "USB-накопитель"}},
    {{"开启大容量存储", "開啟大容量儲存", "Enter Mass Storage", "マスストレージを開始", "대용량 저장소 시작", "Activer stockage USB", "Massenspeicher starten", "Включить накопитель"}},
    {{"大容量存储模式生效中", "大容量儲存模式生效中", "Mass Storage Active", "マスストレージ有効中", "대용량 저장소 활성", "Stockage USB actif", "Massenspeicher aktiv", "Режим накопителя"}},
    {{"退出前，请先在电脑上弹出设备。", "退出前，請先在電腦上退出裝置。", "Safely eject from your PC before exiting.", "終了前に PC からデバイスを取り出してください。", "종료 전 PC에서 안전하게 제거하세요.", "Éjectez l'appareil sur PC avant de quitter.", "Vor dem Beenden am PC auswerfen.", "Извлеките устройство на ПК перед выходом."}},
    {{"ADB 调试", "ADB 偵錯", "ADB Debugging", "ADB デバッグ", "ADB 디버깅", "Débogage ADB", "ADB-Debugging", "Отладка ADB"}},
    {{"后台界面保留", "背景介面保留", "Background UI Cache", "バックグラウンド保持", "백그라운드 UI 유지", "Cache apps actives", "Hintergrund-Cache", "Кэш приложений"}},
    {{"界面动画过渡", "介面動畫過渡", "Page Transitions", "画面遷移アニメ", "화면 전환 효과", "Transitions", "Seitenübergänge", "Анимации"}},
    {{"曲库封面加载", "曲庫封面載入", "Library Cover Loading", "ジャケット読込設定", "앨범 커버 로딩", "Chargement pochettes", "Cover-Laden", "Загрузка обложек"}},
    {{"资源占用调试", "資源佔用偵錯", "Performance Overlay", "パフォーマンス表示", "성능 오버레이", "Moniteur perf.", "Leistungsanzeige", "Монитор ресурсов"}},
    {{"刷新搜索", "重新搜尋", "Scan", "スキャン", "검색", "Rechercher", "Suchen", "Поиск"}},

    /* ---- Control Center ---- */
    {{"控制中心", "控制中心", "Control Center", "コントロール", "제어 센터", "Centre de contrôle", "Kontrollzentrum", "Управление"}},
    {{"编辑控制中心", "編輯控制中心", "Edit Controls", "タイル編集", "타일 편집", "Modifier", "Bearbeiten", "Изменить"}},
    {{"隐藏的控制块", "隱藏的控制塊", "Hidden Tiles", "非表示タイル", "숨겨진 타일", "Tuiles masquées", "Ausgeblendete Kacheln", "Скрытые плитки"}},
    {{"所有控制块均已显示", "所有控制塊均已顯示", "All tiles are shown", "すべてのタイルが表示中", "모든 타일이 표시됨", "Toutes affichées", "Alle Kacheln sichtbar", "Все плитки показаны"}},
    {{"通知", "通知", "Notifications", "通知", "알림", "Notifications", "Mitteilungen", "Уведомления"}},
    {{"暂无通知", "暫無通知", "No Notifications", "通知はありません", "알림 없음", "Aucune notification", "Keine Mitteilungen", "Нет уведомлений"}},
    {{"已隐藏（点击添加）", "已隱藏（點擊新增）", "Hidden (Tap to add)", "非表示（タップで追加）", "숨겨진 타일 (탭하여 추가)", "Masqués (Appuyer)", "Ausgeblendet", "Скрытые (нажмите)"}},
    {{"截屏", "截圖", "Screenshot", "スクショ", "스크린샷", "Capture", "Screenshot", "Скриншот"}},
    {{"常亮", "常亮", "Keep On", "常時点灯", "화면 유지", "Toujours on", "Dauer-An", "Не гасить"}},
    {{"保持常亮", "保持常亮", "Keep On", "常時点灯", "화면 유지", "Rester allumé", "Dauer-An", "Не гасить"}},
    {{"音效", "音效", "Sound FX", "サウンド", "음향 효과", "Audio FX", "Klang", "Эквалайзер"}},
    {{"重低音", "重低音", "Bass", "重低音", "저음", "Basses", "Bass", "Бас"}},
    {{"哈斯", "哈斯", "Haas", "ハース", "하스", "Haas", "Haas", "Хаас"}},
    {{"哈斯环绕", "哈斯環繞", "Haas", "ハース", "하스 서라운드", "Haas", "Haas", "Хаас"}},
    {{"MTP", "MTP", "MTP", "MTP", "MTP", "MTP", "MTP", "MTP"}},
    {{"MTP 传输", "MTP 傳輸", "MTP", "MTP 転送", "MTP 전송", "MTP", "MTP", "MTP"}},
    {{"ADB", "ADB", "ADB", "ADB", "ADB", "ADB", "ADB", "ADB"}},
    {{"ADB 调试", "ADB 偵錯", "ADB", "ADB", "ADB 디버깅", "ADB", "ADB", "ADB"}},
    {{"切换中…", "切換中…", "Switching…", "切替中…", "전환 중…", "Bascule…", "Wechsle…", "Переключение…"}},
    {{"自动熄屏", "自動熄屏", "Auto Sleep", "自動消灯", "자동 꺼짐", "Veille auto", "Auto-Aus", "Автовыкл."}},
    {{"轻触保存", "輕觸儲存", "Tap to capture", "タップで保存", "탭하여 저장", "Appuyer", "Tippen", "Снять"}},
    {{"接收中", "接收中", "Streaming", "受信中", "수신 중", "Réception", "Empfang", "Приём"}},
    {{"单曲增益", "單曲增益", "Track Gain", "トラック", "트랙 게인", "Piste", "Titel", "Трек"}},
    {{"专辑增益", "專輯增益", "Album Gain", "アルバム", "앨범 게인", "Album", "Album", "Альбом"}},
    {{"已就绪", "已就緒", "Ready", "準備完了", "준비됨", "Prêt", "Bereit", "Готово"}},
    {{"等待网络", "等待網路", "Waiting Wi-Fi", "ネット待ち", "네트워크 대기", "Attente réseau", "Warte auf Netz", "Ждёт сеть"}},
    {{"启动中", "啟動中", "Starting", "起動中", "시작 중", "Démarrage", "Startet", "Запуск"}},
    {{"本地音乐", "本地音樂", "Local Music", "ローカル音楽", "로컬 음악", "Musique locale", "Lokale Musik", "Локальная музыка"}},
    {{"未知曲目", "未知曲目", "Unknown Track", "不明な曲", "알 수 없는 곡", "Piste inconnue", "Unbekannter Titel", "Неизвестный трек"}},
    {{"未在播放", "未在播放", "Not Playing", "再生停止中", "재생 중 아님", "À l'arrêt", "Keine Wiedergabe", "Не играет"}},
    {{"暂无播放", "暫無播放", "Not Playing", "再生停止中", "재생 중 아님", "À l'arrêt", "Keine Wiedergabe", "Не играет"}},
    {{"已暂停", "已暫停", "Paused", "一時停止", "일시정지", "En pause", "Pausiert", "Пауза"}},
    {{"上一次播放", "上一次播放", "Last Played", "前回の再生", "최근 재생", "Dernière lecture", "Zuletzt", "Прошлый трек"}},
    {{"轻触打开音乐", "輕觸開啟音樂", "Tap to open Music", "タップして音楽を開く", "탭하여 음악 열기", "Ouvrir la musique", "Musik öffnen", "Открыть музыку"}},
    {{"外观", "外觀", "Appearance", "外観", "화면 테마", "Apparence", "Darstellung", "Оформление"}},
    {{"全局切换为 Material 3 深色界面主题。", "全域切換為 Material 3 深色介面主題。", "Switch the entire system to Material 3 dark theme.", "システム全体を Material 3 ダークテーマに切り替えます。", "시스템 전체를 Material 3 다크 테마로 전환합니다.", "Passer tout le système en thème sombre Material 3.", "Gesamtes System auf dunkles Material 3-Design umschalten.", "Переключить интерфейс на тёмную тему Material 3."}},
    {{"切换系统界面与各内置应用的显示语言。", "切換系統介面與各內建應用的顯示語言。", "Choose the display language for the system and apps.", "システムとアプリの表示言語を選択します。", "시스템 및 기본 앱의 표시 언어를 선택합니다.", "Choisir la langue d'affichage du système et des apps.", "Anzeigesprache für System und Apps auswählen.", "Выберите язык интерфейса системы и приложений."}},
    {{"正在退出…", "正在退出…", "Exiting…", "終了中…", "종료 중…", "Sortie…", "Beende…", "Выход…"}},
    {{"+ 添加", "+ 新增", "+ Add", "+ 追加", "+ 추가", "+ Ajouter", "+ Hinzuf.", "+ Доб."}},
    {{"已删除空白桌面页", "已刪除空白桌面頁", "Empty page removed", "空白ページを削除", "빈 페이지 삭제됨", "Page vide supprimée", "Leere Seite entfernt", "Страница удалена"}},
    {{"已添加小组件", "已新增小工具", "Widget added", "ウィジェットを追加", "위젯 추가됨", "Widget ajouté", "Widget hinzugefügt", "Виджет добавлен"}},
    {{"已更新底部 Dock", "已更新底部 Dock", "Dock updated", "ドックを更新", "독 업데이트됨", "Dock mis à jour", "Dock aktualisiert", "Док обновлён"}},
    {{"已退出大容量存储模式", "已退出大容量儲存模式", "Exited Mass Storage", "マスストレージ終了", "대용량 저장소 종료", "Stockage USB quitté", "Massenspeicher beendet", "Режим накопителя завершён"}},

    /* ---- Music App ---- */
    {{"正在播放", "正在播放", "Now Playing", "再生中", "지금 재생 중", "En cours", "Wiedergabe", "Сейчас играет"}},
    {{"最爱艺人", "最愛藝人", "Favorite Artists", "お気に入りアーティスト", "즐겨찾는 아티스트", "Artistes favoris", "Lieblingskünstler", "Любимые артисты"}},
    {{"爱听艺人", "愛聽藝人", "Favorite Artists", "お気に入りアーティスト", "즐겨찾는 아티스트", "Artistes favoris", "Lieblingskünstler", "Любимые артисты"}},
    {{"最近播放", "最近播放", "Recently Played", "最近再生", "최근 재생", "Récemment écouté", "Zuletzt gespielt", "Недавние"}},
    {{"艺人", "藝人", "Artists", "アーティスト", "아티스트", "Artistes", "Künstler", "Артисты"}},
    {{"曲库", "曲庫", "Library", "ライブラリ", "라이브러리", "Titres", "Mediathek", "Медиатека"}},
    {{"文件夹", "資料夾", "Folders", "フォルダ", "폴더", "Dossiers", "Ordner", "Папки"}},
    {{"专辑", "專輯", "Albums", "アルバム", "앨범", "Albums", "Alben", "Альбомы"}},
    {{"歌曲", "歌曲", "Songs", "曲", "곡", "Titres", "Titel", "Треки"}},
    {{"播放全部", "播放全部", "Play All", "すべて再生", "모두 재생", "Tout lire", "Alle abspielen", "Играть всё"}},
    {{"随机播放", "隨機播放", "Shuffle", "シャッフル", "셔플 재생", "Aléatoire", "Zufall", "Перемешать"}},
    {{"顺序播放", "順序播放", "Sequential", "順番再生", "순차 재생", "Séquentiel", "Reihenfolge", "По порядку"}},
    {{"列表循环", "列表循環", "Repeat All", "全曲リピート", "전체 반복", "Répéter tout", "Alle wiederholen", "Повтор списка"}},
    {{"单曲循环", "單曲循環", "Repeat One", "1曲リピート", "한 곡 반복", "Répéter un titre", "Titel wiederholen", "Повтор трека"}},
    {{"已添加到我喜欢", "已加入我喜歡", "Added to Favorites", "お気に入りに追加しました", "즐겨찾기에 추가됨", "Ajouté aux favoris", "Zu Favoriten hinzugefügt", "Добавлено в избранное"}},
    {{"已取消收藏", "已取消收藏", "Removed from Favorites", "お気に入りから削除しました", "즐겨찾기에서 제거됨", "Retiré des favoris", "Aus Favoriten entfernt", "Удалено из избранного"}},
    /* ---- OOBE & Major Scan ---- */
    {{"欢迎使用 Shelf", "歡迎使用 Shelf", "Welcome to Shelf", "Shelf へようこそ", "Shelf에 오신 것을 환영합니다", "Bienvenue sur Shelf", "Willkommen bei Shelf", "Добро пожаловать в Shelf"}},
    {{"选择您的系统语言", "選擇您的系統語言", "Choose your system language", "システム言語を選択", "시스템 언어를 선택하세요", "Choisissez votre langue", "Systemsprache wählen", "Выберите язык системы"}},
    {{"连接 WLAN", "連接 WLAN", "Connect to Wi-Fi", "Wi-Fi に接続", "Wi-Fi 연결", "Connexion Wi-Fi", "Mit WLAN verbinden", "Подключение к Wi-Fi"}},
    {{"开启 WLAN 以连接网络", "開啟 WLAN 以連接網路", "Turn on Wi-Fi to connect", "Wi-Fi をオンにして接続", "Wi-Fi를 켜서 연결하세요", "Activez le Wi-Fi", "WLAN aktivieren", "Включите Wi-Fi"}},
    {{"开启 WLAN", "開啟 WLAN", "Enable Wi-Fi", "Wi-Fi をオン", "Wi-Fi 켜기", "Activer le Wi-Fi", "WLAN einschalten", "Включить Wi-Fi"}},
    {{"选择要连接的网络", "選擇要連接的網路", "Choose a network to join", "接続するネットワークを選択", "연결할 네트워크 선택", "Choisir un réseau", "Netzwerk auswählen", "Выберите сеть"}},
    {{"您也可以跳过此步，稍后在设置中连接 WLAN", "您也可以略過此步，稍後在設定中連接 WLAN", "You can skip this step and connect later in Settings", "スキップして後で設定から接続できます", "건너뛰고 나중에 설정에서 연결할 수 있습니다", "Vous pouvez ignorer et vous connecter plus tard", "Sie können dies überspringen und später verbinden", "Можно пропустить и подключиться позже"}},
    {{"暂未发现可用网络", "暫未發現可用網路", "No networks found yet", "ネットワークが見つかりません", "사용 가능한 네트워크 없음", "Aucun réseau trouvé", "Keine Netzwerke gefunden", "Сети не найдены"}},
    {{"正在搜索附近网络…", "正在搜尋附近網路…", "Scanning nearby networks…", "近くのネットワークを検索中…", "주변 네트워크 검색 중…", "Recherche de réseaux…", "Suche nach Netzwerken…", "Поиск сетей…"}},
    {{"输入 Wi-Fi 密码", "輸入 Wi-Fi 密碼", "Enter Wi-Fi password", "Wi-Fi パスワードを入力", "Wi-Fi 비밀번호 입력", "Mot de passe Wi-Fi", "WLAN-Passwort eingeben", "Введите пароль Wi-Fi"}},
    {{"设置时区", "設定時區", "Set Time Zone", "タイムゾーン設定", "시간대 설정", "Fuseau horaire", "Zeitzone festlegen", "Часовой пояс"}},
    {{"选择所在时区以显示准确时间", "選擇所在時區以顯示準確時間", "Select your time zone for accurate time", "正確な時刻のタイムゾーンを選択", "정확한 시간을 위해 시간대를 선택하세요", "Sélectionnez votre fuseau horaire", "Zeitzone für genaue Uhrzeit wählen", "Выберите часовой пояс"}},
    {{"个性化主题", "個人化主題", "Personalize Theme", "テーマをカスタマイズ", "테마 개인화", "Personnaliser le thème", "Design anpassen", "Оформление"}},
    {{"选择外观模式与桌面图标包", "選擇外觀模式與桌面圖示包", "Choose appearance mode and icon pack", "外観モードとアイコンパックを選択", "화면 모드와 아이콘 팩 선택", "Choisissez l'apparence et les icônes", "Erscheinungsbild und Icon-Paket wählen", "Выберите тему и набор иконок"}},
    {{"上一步", "上一步", "Back", "戻る", "이전", "Retour", "Zurück", "Назад"}},
    {{"下一步", "下一步", "Next", "次へ", "다음", "Suivant", "Weiter", "Далее"}},
    {{"跳过", "略過", "Skip", "スキップ", "건너뛰기", "Ignorer", "Überspringen", "Пропустить"}},
    {{"开始使用", "開始使用", "Get Started", "はじめる", "시작하기", "Commencer", "Loslegen", "Начать"}},
    {{"进入桌面", "進入桌面", "Go to Home", "ホームへ", "홈으로", "Aller à l'accueil", "Zum Startbildschirm", "На главный экран"}},
    {{"扫描中…", "掃描中…", "Scanning…", "スキャン中…", "스캔 중…", "Analyse…", "Scannen…", "Сканирование…"}},
    {{"您的曲库已扫描完成", "您的曲庫已掃描完成", "Your Music Library Is Ready", "音楽ライブラリのスキャン完了", "음악 라이브러리 스캔 완료", "Bibliothèque musicale prête", "Musikbibliothek ist bereit", "Медиатека готова"}},
    {{"已索引 %d 首本地音乐，现在即可开始聆听", "已索引 %d 首本機音樂，現在即可開始聆聽", "%d local tracks indexed and ready to play", "%d 曲をインデックス済み、再生できます", "%d곡 인덱싱 완료, 지금 감상할 수 있습니다", "%d titres locaux indexés", "%d lokale Titel indiziert", "Проиндексировано треков: %d"}},
    {{"曲库准备就绪", "曲庫準備就緒", "Library Ready", "ライブラリ準備完了", "라이브러리 준비 완료", "Bibliothèque prête", "Bibliothek bereit", "Медиатека готова"}},
    {{"暂未发现本地音乐，可随时通过 USB 拷入或使用在线应用", "暫未發現本機音樂，可隨時透過 USB 拷入或使用線上應用", "No local music yet. Copy via USB or use online apps anytime", "ローカル曲はまだありません。USBやアプリで追加できます", "로컬 음악이 없습니다. USB나 온라인 앱을 이용하세요", "Aucune musique locale. Ajoutez-en via USB ou apps", "Noch keine lokale Musik. Per USB oder Apps hinzufügen", "Локальной музыки нет. Добавьте по USB или через приложения"}},
    {{"请等待曲库索引完成后进入桌面", "請等待曲庫索引完成後進入桌面", "Please wait for indexing to finish before entering Home", "スキャン完了までお待ちください", "스캔이 완료될 때까지 기다려 주세요", "Veuillez attendre la fin de l'indexation", "Bitte warten Sie, bis das Scannen abgeschlossen ist", "Дождитесь завершения индексации"}},
    {{"正在读取音频标签…", "正在讀取音訊標籤…", "Reading audio metadata…", "オーディオタグを読み込み中…", "오디오 태그 읽는 중…", "Lecture des métadonnées…", "Audiodaten werden gelesen…", "Чтение тегов…"}},
    {{"准备进入桌面", "準備進入桌面", "Ready for Home", "ホームへ進む準備完了", "홈으로 이동 준비 완료", "Prêt pour l'accueil", "Bereit für den Startbildschirm", "Готово к запуску"}},
    {{"后台音乐服务正在启动，稍后将自动完成曲库索引", "背景音樂服務正在啟動，稍後將自動完成曲庫索引", "Music service is starting; indexing will finish automatically", "音楽サービスを起動中です", "음악 서비스가 시작 중입니다", "Le service musical démarre", "Musikdienst wird gestartet", "Запуск музыкального сервиса"}},
    {{"正在更新曲库", "正在更新曲庫", "Updating Music Library", "ライブラリを更新中", "음악 라이브러리 업데이트 중", "Mise à jour de la bibliothèque", "Musikbibliothek wird aktualisiert", "Обновление медиатеки"}},
    {{"检测到曲库有较大变动，正在建立索引…", "偵測到曲庫有較大變動，正在建立索引…", "Major library changes detected, building index…", "大きな変更を検出、インデックスを作成中…", "큰 변경 사항이 감지되어 인덱스를 생성 중…", "Changements importants détectés, indexation…", "Größere Änderungen erkannt, Indizierung…", "Обнаружены изменения, индексация…"}},
    {{"正在检查文件目录…", "正在檢查檔案目錄…", "Checking directories…", "フォルダを確認中…", "디렉터리 확인 중…", "Vérification des dossiers…", "Ordner werden geprüft…", "Проверка папок…"}},
    {{"您可以先返回桌面使用其他应用，扫描将在后台继续", "您可以先返回桌面使用其他應用，掃描將在背景繼續", "You can return Home and use other apps while scanning continues", "ホームに戻って他のアプリを使えます（バックグラウンド継続）", "홈으로 돌아가 다른 앱을 사용할 수 있습니다", "Vous pouvez utiliser d'autres apps pendant l'analyse", "Sie können andere Apps nutzen, während weiter gescannt wird", "Можно вернуться на главный экран, сканирование продолжится в фоне"}},
    {{"重新体验首次启动向导", "重新體驗首次啟動精靈", "Replay Setup Wizard", "初期設定ウィザードを再表示", "초기 설정 마법사 다시 보기", "Relancer l'assistant de configuration", "Einrichtungsassistent erneut starten", "Повторить мастер настройки"}},
    {{"播放队列", "播放佇列", "Play Queue", "再生キュー", "재생 대기열", "File de lecture", "Warteschlange", "Очередь"}},
    {{"搜索歌曲、艺人、专辑…", "搜尋歌曲、藝人、專輯…", "Search songs, artists, albums…", "曲・アーティスト・アルバム検索…", "곡, 아티스트, 앨범 검색…", "Rechercher titres, artistes…", "Titel, Künstler, Alben suchen…", "Поиск треков, артистов…"}},
    {{"搜索艺人", "搜尋藝人", "Search artists", "アーティスト検索", "아티스트 검색", "Rechercher artistes", "Künstler suchen", "Поиск артистов"}},
    {{"搜索专辑", "搜尋專輯", "Search albums", "アルバム検索", "앨범 검색", "Rechercher albums", "Alben suchen", "Поиск альбомов"}},
    {{"下一首播放", "下一首播放", "Play Next", "次に再生", "다음에 재생", "Lire ensuite", "Als Nächstes", "Играть далее"}},
    {{"添加到播放队列", "新增至播放佇列", "Add to Queue", "キューに追加", "대기열에 추가", "Ajouter à la file", "Zur Warteschlange", "В очередь"}},
    {{"替换队列并播放", "取代佇列並播放", "Replace Queue & Play", "キューを置換して再生", "대기열 교체 재생", "Remplacer et lire", "Ersetzen & abspielen", "Заменить очередь"}},

    /* ---- App Store ---- */
    {{"应用", "應用", "Apps", "アプリ", "앱", "Apps", "Apps", "Приложения"}},
    {{"选项", "選項", "Options", "オプション", "옵션", "Options", "Optionen", "Опции"}},
    {{"全部", "全部", "All", "すべて", "전체", "Tous", "Alle", "Все"}},
    {{"已安装", "已安裝", "Installed", "インストール済み", "설치됨", "Installés", "Installiert", "Установлено"}},
    {{"原生应用", "原生應用", "Native", "ネイティブ", "네이티브", "Natifs", "Nativ", "Нативные"}},
    {{"安装", "安裝", "Install", "インストール", "설치", "Installer", "Installieren", "Установить"}},
    {{"更新", "更新", "Update", "アップデート", "업데이트", "Mettre à jour", "Aktualisieren", "Обновить"}},
    {{"打开", "開啟", "Open", "開く", "열기", "Ouvrir", "Öffnen", "Открыть"}},
    {{"卸载", "解除安裝", "Uninstall", "削除", "제거", "Désinstaller", "Entfernen", "Удалить"}},
    {{"应用主题", "套用主題", "Apply", "適用", "적용", "Appliquer", "Anwenden", "Применить"}},
    {{"图标主题包", "圖示主題包", "Icon Theme Packs", "アイコンテーマ", "아이콘 테마 팩", "Packs d'icônes", "Icon-Pakete", "Темы иконок"}},
    {{"桌面图标主题 · 安装后可一键应用", "桌面圖示主題 · 安裝後可一鍵套用", "Desktop icon themes · Tap to apply", "アイコンテーマ · インストール後すぐ適用", "아이콘 테마 · 설치 후 바로 적용", "Thèmes d'icônes · Appliquer en un clic", "Icon-Designs · Sofort anwenden", "Темы иконок · Применение в 1 клик"}},
    {{"更新检查与已安装项目管理", "更新檢查與已安裝項目管理", "Updates & installed manager", "更新確認とインストール管理", "업데이트 및 설치 항목 관리", "Mises à jour et gestion", "Updates & Verwaltung", "Обновления и удаление"}},
    {{"更新管理", "更新管理", "Updates", "アップデート管理", "업데이트 관리", "Mises à jour", "Updates", "Обновления"}},
    {{"所有内容均为最新", "所有內容均為最新", "Everything is up to date", "すべて最新です", "모두 최신 상태입니다", "Tout est à jour", "Alles ist aktuell", "Всё обновлено"}},
    {{"检查更新", "檢查更新", "Check for updates", "更新を確認", "업데이트 확인", "Rechercher des mises à jour", "Nach Updates suchen", "Проверить обновления"}},
    {{"全部更新", "全部更新", "Update All", "すべて更新", "모두 업데이트", "Tout MàJ", "Alle Upd.", "Обновить всё"}},
    {{"检查与网络", "檢查與網路", "Updates & Network", "更新とネットワーク", "업데이트 및 네트워크", "Réseau & MàJ", "Updates & Netz", "Сеть и обновления"}},
    {{"自动检查更新", "自動檢查更新", "Auto-Check Updates", "自動アップデート確認", "자동 업데이트 확인", "Vérif. auto", "Auto-Update-Suche", "Автопроверка обновлений"}},
    {{"GitHub 加速代理", "GitHub 加速代理", "GitHub Proxy", "GitHub プロキシ", "GitHub 프록시", "Proxy GitHub", "GitHub-Proxy", "Прокси GitHub"}},
    {{"直连", "直連", "Direct", "直接接続", "직접 연결", "Direct", "Direkt", "Напрямую"}},
    {{"卸载管理", "解除安裝管理", "Uninstall Manager", "アンインストール管理", "제거 관리", "Désinstallation", "Deinstallation", "Удаление"}},
    {{"当前正在使用", "目前正在使用", "Currently active", "現在使用中", "현재 사용 중", "Actuellement actif", "Derzeit aktiv", "Сейчас используется"}},
    {{"已安装到本地", "已安裝到本地", "Installed locally", "インストール済み", "설치됨", "Installé", "Installiert", "Установлено"}},

    /* ---- Utility Apps ---- */
    {{"闹钟", "鬧鐘", "Alarm", "アラーム", "알람", "Alarme", "Wecker", "Будильник"}},
    {{"计时器", "計時器", "Timer", "タイマー", "타이머", "Minuteur", "Timer", "Таймер"}},
    {{"秒表", "碼錶", "Stopwatch", "ストップウォッチ", "스톱워치", "Chrono", "Stoppuhr", "Секундомер"}},
    {{"照片", "照片", "Photos", "写真", "사진", "Photos", "Fotos", "Фото"}},
    {{"相册", "相簿", "Albums", "アルバム", "앨범", "Albums", "Alben", "Альбомы"}},
    {{"全部视频", "全部影片", "All Videos", "すべての動画", "모든 동영상", "Toutes les vidéos", "Alle Videos", "Все видео"}},
    {{"新建记事", "新增記事", "New Note", "新規メモ", "새 메모", "Nouvelle note", "Neue Notiz", "Новая заметка"}},
    {{"游戏", "遊戲", "Games", "ゲーム", "게임", "Jeux", "Spiele", "Игры"}},

    /* ---- Physical Keys & Actions ---- */
    {{"电源键", "電源鍵", "Power Key", "電源ボタン", "전원 버튼", "Bouton marche", "Ein/Aus-Taste", "Кнопка питания"}},
    {{"播放键", "播放鍵", "Play Button", "再生ボタン", "재생 버튼", "Bouton lecture", "Wiedergabetaste", "Кнопка воспроизв."}},
    {{"下一曲键", "下一曲鍵", "Next Button", "次へボタン", "다음 곡 버튼", "Bouton suivant", "Weiter-Taste", "Кнопка след. трек"}},
    {{"音量 +", "音量 +", "Volume +", "音量 +", "볼륨 +", "Volume +", "Lauter (+)", "Громкость +"}},
    {{"音量 -", "音量 -", "Volume -", "音量 -", "볼륨 -", "Volume -", "Leiser (-)", "Громкость -"}},
    {{"单击", "單擊", "Single Press", "単押し", "한 번 누르기", "Appui simple", "Einmal drücken", "Нажатие"}},
    {{"双击", "雙擊", "Double Press", "2回押し", "두 번 누르기", "Double appui", "Doppelklick", "Двойное нажатие"}},
    {{"长按", "長按", "Long Press", "長押し", "길게 누르기", "Appui long", "Lange drücken", "Удержание"}},
    {{"无动作", "無動作", "None", "なし", "동작 없음", "Aucune", "Keine", "Нет"}},
    {{"播放/暂停", "播放/暫停", "Play / Pause", "再生 / 一時停止", "재생 / 일시정지", "Lecture / Pause", "Wiedergabe / Pause", "Воспр. / Пауза"}},
    {{"下一曲", "下一曲", "Next Track", "次の曲", "다음 곡", "Piste suivante", "Nächster Titel", "Следующий трек"}},
    {{"上一曲", "上一曲", "Previous Track", "前の曲", "이전 곡", "Piste précédente", "Vorheriger Titel", "Предыдущий трек"}},
    {{"开关屏幕", "開關螢幕", "Toggle Screen", "画面オン/オフ", "화면 켜기/끄기", "Écran on/off", "Bildschirm ein/aus", "Вкл/выкл экран"}},
    {{"关机", "關機", "Power Off", "電源オフ", "전원 끄기", "Éteindre", "Ausschalten", "Выключение"}},
    {{"快进", "快進", "Seek Forward", "早送り", "빨리 감기", "Avance rapide", "Vorspulen", "Перемотка вперёд"}},
    {{"快退", "快退", "Seek Backward", "早戻し", "되감기", "Retour rapide", "Zurückspulen", "Перемотка назад"}},
    {{"电源键为系统保留按键，不支持自定义。锁屏与休屏状态下可直接操作按键而无需亮屏。", "電源鍵為系統保留按鍵，不支援自訂。鎖屏與休屏狀態下可直接操作按鍵而無需亮屏。", "Power key is reserved by the system. Custom buttons work directly while locked or screen-off.", "電源ボタンはシステム専用です。ロック中・画面消灯中でもカスタムボタンはそのまま操作できます。", "전원 버튼은 시스템 예약 키입니다. 잠금 및 화면 꺼짐 상태에서도 버튼 조작이 가능합니다.", "Le bouton marche est réservé. Les touches fonctionnent écran éteint ou verrouillé.", "Die Ein/Aus-Taste ist reserviert. Tasten funktionieren auch bei gesperrtem/ausgeschaltetem Bildschirm.", "Кнопка питания зарезервирована. Кнопки работают при блокировке и выключенном экране."}},

    /* ---- Wi-Fi, Bluetooth, More Connections ---- */
    {{"启用 WLAN", "啟用 WLAN", "Enable Wi-Fi", "Wi-Fi を有効化", "Wi-Fi 사용", "Activer le Wi-Fi", "WLAN aktivieren", "Включить Wi-Fi"}},
    {{"WLAN 已关闭", "WLAN 已關閉", "Wi-Fi is Off", "Wi-Fi オフ", "Wi-Fi 꺼짐", "Wi-Fi désactivé", "WLAN ist aus", "Wi-Fi выключен"}},
    {{"已保存网络", "已儲存網路", "Saved Networks", "保存済みネットワーク", "저장된 네트워크", "Réseaux enregistrés", "Gespeicherte Netze", "Сохранённые сети"}},
    {{"可用网络", "可用網路", "Available Networks", "利用可能なネットワーク", "사용 가능한 네트워크", "Réseaux disponibles", "Verfügbare Netze", "Доступные сети"}},
    {{"开机时记住 WLAN 状态", "開機時記住 WLAN 狀態", "Remember Wi-Fi on Boot", "起動時に Wi-Fi 状態を復元", "부팅 시 Wi-Fi 상태 기억", "Mémoriser l'état Wi-Fi", "WLAN-Status merken", "Помнить Wi-Fi при старте"}},
    {{"输入密码", "輸入密碼", "Enter password", "パスワードを入力", "비밀번호 입력", "Mot de passe", "Passwort eingeben", "Введите пароль"}},
    {{"连接", "連線", "Connect", "接続", "연결", "Connecter", "Verbinden", "Подключить"}},
    {{"自动回连", "自動回連", "Auto-Reconnect", "自動再接続", "자동 재연결", "Reconnexion auto", "Auto-Verbinden", "Автоподключение"}},
    {{"忘记网络", "忘記網路", "Forget Network", "ネットワークを削除", "네트워크 지우기", "Oublier le réseau", "Netzwerk entfernen", "Забыть сеть"}},
    {{"扩展应用与原生工具", "擴充應用與原生工具", "Extensions & Native Apps", "拡張アプリとネイティブツール", "확장 앱 및 네이티브 도구", "Extensions et apps natives", "Erweiterungen & Native Apps", "Приложения и утилиты"}},
    {{"启用蓝牙", "啟用藍牙", "Enable Bluetooth", "Bluetooth を有効化", "블루투스 사용", "Activer Bluetooth", "Bluetooth aktivieren", "Включить Bluetooth"}},
    {{"当前可被附近的设备发现。", "目前可被附近的裝置發現。", "Discoverable by nearby devices.", "近くのデバイスから検出可能です。", "주변 기기에서 검색할 수 있습니다.", "Visible par les appareils proches.", "Für Geräte in der Nähe sichtbar.", "Устройство видимо для других."}},
    {{"蓝牙DAC", "藍牙DAC", "Bluetooth DAC", "Bluetooth DAC", "블루투스 DAC", "DAC Bluetooth", "Bluetooth-DAC", "Bluetooth ЦАП"}},
    {{"启用蓝牙DAC", "啟用藍牙DAC", "Enable Bluetooth DAC", "Bluetooth DAC を有効化", "블루투스 DAC 사용", "Activer DAC Bluetooth", "Bluetooth-DAC aktivieren", "Включить Bluetooth ЦАП"}},
    {{"蓝牙设置", "藍牙設定", "Bluetooth Settings", "Bluetooth 設定", "블루투스 설정", "Paramètres Bluetooth", "Bluetooth-Einstellungen", "Настройки Bluetooth"}},
    {{"开机记住蓝牙状态", "開機記住藍牙狀態", "Remember Bluetooth on Boot", "起動時に Bluetooth 状態を復元", "부팅 시 블루투스 상태 기억", "Mémoriser Bluetooth", "Bluetooth-Status merken", "Помнить Bluetooth"}},
    {{"编码器", "編碼器", "Encoder (TX)", "エンコーダ (送信)", "인코더 (송신)", "Encodeur (TX)", "Encoder (TX)", "Кодеки (TX)"}},
    {{"解码器", "解碼器", "Decoder (RX)", "デコーダ (受信)", "디코더 (수신)", "Décodeur (RX)", "Decoder (RX)", "Декодеры (RX)"}},
    {{"显示无名称的蓝牙设备", "顯示無名稱的藍牙裝置", "Show Unnamed Devices", "名前なしの機器を表示", "이름 없는 기기 표시", "Afficher sans nom", "Unbenannte anzeigen", "Без имени"}},
    {{"在正在播放界面显示播放信息", "在正在播放介面顯示播放資訊", "Show Track Info on Now Playing", "再生画面に曲情報を表示", "재생 화면에 곡 정보 표시", "Afficher infos piste", "Titelinfo anzeigen", "Инфо о треке на экране"}},
    {{"蓝牙音频同步", "藍牙音訊同步", "Bluetooth Audio Sync", "Bluetooth 音声同期", "블루투스 오디오 동기화", "Synchro audio BT", "BT-Audio-Sync", "Синхр. BT-аудио"}},
    {{"已配对设备", "已配對裝置", "Paired Devices", "ペアリング済み", "페어링된 기기", "Appareils appairés", "Gekoppelte Geräte", "Сопряжённые"}},
    {{"可用设备", "可用裝置", "Available Devices", "利用可能なデバイス", "사용 가능한 기기", "Appareils disponibles", "Verfügbare Geräte", "Доступные"}},
    {{"无线投送", "無線投送", "Wireless Casting", "ワイヤレスキャスト", "무선 캐스트", "Diffusion sans fil", "Drahtloses Streaming", "Беспроводная передача"}},
    {{"读取外接存储", "讀取外接儲存", "Read External Storage", "外部ストレージ読込", "외부 저장소 읽기", "Stockage externe", "Externer Speicher", "Внешний накопитель"}},
    {{"重新扫描", "重新掃描", "Rescan", "再スキャン", "다시 스캔", "Rescanner", "Neu scannen", "Пересканировать"}},

    /* ---- Sound, Playback, EQ, PEQ, MSEB, Sound FX ---- */
    {{"音量", "音量", "Volume", "音量", "볼륨", "Volume", "Lautstärke", "Громкость"}},
    {{"系统音量", "系統音量", "System Volume", "システム音量", "시스템 볼륨", "Volume système", "Systemlautstärke", "Системная громкость"}},
    {{"限制", "限制", "Limits", "制限", "제한", "Limites", "Begrenzung", "Ограничения"}},
    {{"最大音量限制", "最大音量限制", "Max Volume Limit", "最大音量制限", "최대 볼륨 제한", "Volume maximum", "Max. Lautstärke", "Макс. громкость"}},
    {{"开机", "開機", "Startup", "起動時", "시작 시", "Démarrage", "Start", "При запуске"}},
    {{"开机时固定音量", "開機時固定音量", "Fixed Boot Volume", "起動時の音量を固定", "부팅 시 고정 볼륨", "Volume fixe au démarrage", "Feste Startlautstärke", "Фикс. громкость старта"}},
    {{"开机音量", "開機音量", "Boot Volume", "起動音量", "부팅 볼륨", "Volume de démarrage", "Startlautstärke", "Громкость при старте"}},
    {{"单次按键音量步进", "單次按鍵音量步進", "Volume Step Size", "音量ステップ幅", "볼륨 조절 단계", "Pas de volume", "Lautstärkeschritt", "Шаг громкости"}},
    {{"增益与输出", "增益與輸出", "Gain & Output", "ゲインと出力", "게인 및 출력", "Gain et sortie", "Gain & Ausgang", "Усиление и выход"}},
    {{"增益", "增益", "Gain", "ゲイン", "게인", "Gain", "Gain", "Усиление"}},
    {{"3.5 毫米输出", "3.5 毫米輸出", "3.5mm Headphone Out", "3.5mm 出力", "3.5mm 출력", "Sortie 3,5 mm", "3,5-mm-Ausgang", "Выход 3.5 мм"}},
    {{"超低", "超低", "Ultra Low", "超低", "초저", "Très bas", "Sehr niedrig", "Ультранизкий"}},
    {{"标准", "標準", "Standard", "標準", "표준", "Standard", "Standard", "Стандарт"}},
    {{"高", "高", "High", "高", "높음", "Élevé", "Hoch", "Высокий"}},
    {{"在使用高灵敏度耳机时可以启用，防止音量过高", "在使用高靈敏度耳機時可以啟用，防止音量過高", "Recommended for high-sensitivity IEMs to prevent excessive volume.", "高感度イヤホン使用時の過大音量を防ぎます。", "고감도 이어폰 사용 시 과도한 볼륨을 방지합니다.", "Recommandé pour les écouteurs très sensibles.", "Empfohlen für empfindliche Kopfhörer.", "Рекомендуется для чувствительных наушников."}},
    {{"防止削波", "防止削波", "Prevent Clipping", "クリッピング防止", "클리핑 방지", "Anti-écrêtage", "Clipping verhindern", "Защита от клиппинга"}},
    {{"前置增益 (Preamp)", "前置增益 (Preamp)", "Preamp", "プリアンプ", "프리앰프", "Préampli", "Vorverstärker", "Предусиление"}},
    {{"无标签曲目补偿", "無標籤曲目補償", "Untagged Track Gain", "タグなし曲の補正", "태그 없는 곡 보정", "Pistes sans tag", "Ohne Tag-Ausgleich", "Треки без тегов"}},
    {{"参数均衡", "參數均衡", "Parametric EQ", "パラメトリック EQ", "파라메트릭 EQ", "EQ paramétrique", "Parametrischer EQ", "Параметрический EQ"}},
    {{"声音增强功能", "聲音增強功能", "Sound Effects", "サウンド効果", "사운드 효과", "Effets audio", "Klangeffekte", "Звуковые эффекты"}},
    {{"立体声宽度", "立體聲寬度", "Stereo Width", "ステレオ幅", "스테레오 확장", "Largeur stéréo", "Stereobreite", "Ширина стерео"}},
    {{"感知型低音增强", "感知型低音增強", "Perceptual Bass", "低音ブースト", "저음 강화", "Basses profondes", "Bassverstärkung", "Усиление баса"}},
    {{"声学抗疲劳", "聲學抗疲勞", "Acoustic Anti-Fatigue", "聴き疲れ軽減", "청취 피로 완화", "Anti-fatigue", "Hörkomfort", "Снижение усталости"}},
    {{"预设", "預設", "Presets", "プリセット", "프리셋", "Préréglages", "Voreinstellungen", "Пресеты"}},
    {{"恢复平直", "恢復平直", "Reset Flat", "フラットに戻す", "초기화", "Réinitialiser", "Zurücksetzen", "Сбросить"}},
    {{"恢复默认 PEQ", "恢復預設 PEQ", "Reset PEQ", "PEQ をリセット", "PEQ 초기화", "Réinit. PEQ", "PEQ zurücksetzen", "Сбросить PEQ"}},
    {{"恢复中性", "恢復中性", "Reset Neutral", "ニュートラルに戻す", "중립으로 초기화", "Réinit. MSEB", "Zurücksetzen", "Сбросить MSEB"}},
    {{"启用均衡器", "啟用均衡器", "Enable EQ", "EQ を有効化", "EQ 사용", "Activer EQ", "EQ aktivieren", "Включить EQ"}},
    {{"启用参数均衡", "啟用參數均衡", "Enable PEQ", "PEQ を有効化", "PEQ 사용", "Activer PEQ", "PEQ aktivieren", "Включить PEQ"}},
    {{"启用 MSEB", "啟用 MSEB", "Enable MSEB", "MSEB を有効化", "MSEB 사용", "Activer MSEB", "MSEB aktivieren", "Включить MSEB"}},
    {{"生效中", "生效中", "Active", "有効", "사용 중", "Actif", "Aktiv", "Активно"}},
    {{"已选", "已選", "Selected", "選択中", "선택됨", "Sélectionné", "Ausgewählt", "Выбрано"}},

    /* ---- Database, Personalize, Lockscreen, Lyrics, WPS ---- */
    {{"排序", "排序", "Sorting", "並び替え", "정렬", "Tri", "Sortierung", "Сортировка"}},
    {{"搜索", "搜尋", "Search", "検索", "검색", "Recherche", "Suche", "Поиск"}},
    {{"分词", "分詞", "Tokenization", "区切り文字", "구분자", "Séparateurs", "Trennzeichen", "Разделители"}},
    {{"选择的分词", "選擇的分詞", "Selected Delimiters", "選択中の区切り文字", "선택된 구분자", "Séparateurs choisis", "Gewählte Trennzeichen", "Выбранные разделители"}},
    {{"分隔符", "分隔符", "Delimiters", "区切り文字", "구분자", "Séparateurs", "Trennzeichen", "Разделители"}},
    {{"歌手", "歌手", "Artists", "アーティスト", "아티스트", "Artistes", "Künstler", "Исполнители"}},
    {{"修改后重新进入音乐应用生效", "修改後重新進入音樂應用生效", "Reopen Music to apply changes", "音楽アプリの再起動後に反映", "음악 앱을 다시 열면 적용됩니다", "Rouvrir Musique pour appliquer", "Musik neu öffnen zum Anwenden", "Переоткройте Музыку"}},
    {{"开启锁屏", "開啟鎖屏", "Enable Lock Screen", "ロック画面を有効化", "잠금 화면 사용", "Activer écran verrouillé", "Sperrbildschirm aktivieren", "Включить экран блокировки"}},
    {{"熄屏时自动锁定", "熄屏時自動鎖定", "Auto-Lock on Sleep", "消灯時に自動ロック", "화면 꺼짐 시 자동 잠금", "Verrouillage auto", "Auto-Sperre", "Автоблокировка"}},
    {{"时钟样式", "時鐘樣式", "Clock Style", "時計スタイル", "시계 스타일", "Style d'horloge", "Uhrstil", "Стиль часов"}},
    {{"音乐卡片样式", "音樂卡片樣式", "Music Card Style", "音楽カードスタイル", "음악 카드 스타일", "Style carte musique", "Musikkarten-Stil", "Карточка плеера"}},
    {{"开启音乐卡片", "開啟音樂卡片", "Show Music Card", "音楽カードを表示", "음악 카드 표시", "Afficher carte musique", "Musikkarte anzeigen", "Показывать карточку"}},
    {{"立即锁屏预览", "立即鎖屏預覽", "Preview Lock Screen", "ロック画面をプレビュー", "잠금 화면 미리보기", "Aperçu verrouillage", "Sperrbildschirm-Vorschau", "Предпросмотр"}},
    {{"正在播放界面 (WPS)", "正在播放介面 (WPS)", "Now Playing (WPS)", "再生画面 (WPS)", "재생 화면 (WPS)", "Lecture (WPS)", "Wiedergabe (WPS)", "Экран плеера (WPS)"}},
    {{"内置主题", "內建主題", "Built-in Theme", "内蔵テーマ", "기본 테마", "Thème intégré", "Integriertes Design", "Встроенная тема"}},
    {{"Shelf 默认", "Shelf 預設", "Shelf Default", "Shelf 標準", "Shelf 기본", "Shelf par défaut", "Shelf Standard", "Shelf стандарт"}},
    {{"Compás 主题", "Compás 主題", "Compás Themes", "Compás テーマ", "Compás 테마", "Thèmes Compás", "Compás-Designs", "Темы Compás"}},
    {{"无预览图", "無預覽圖", "No Preview", "プレビューなし", "미리보기 없음", "Sans aperçu", "Keine Vorschau", "Нет превью"}},
    {{"暂未检测到 Compás 主题", "暫未偵測到 Compás 主題", "No Compás themes found", "Compás テーマが見つかりません", "Compás 테마가 없습니다", "Aucun thème Compás", "Keine Compás-Designs", "Темы Compás не найдены"}},
    {{"实时预览", "即時預覽", "Live Preview", "リアルタイムプレビュー", "실시간 미리보기", "Aperçu en direct", "Live-Vorschau", "Предпросмотр"}},
    {{"歌词大小", "歌詞大小", "Lyrics Size", "歌詞サイズ", "가사 크기", "Taille des paroles", "Liedtextgröße", "Размер текста"}},
    {{"歌词翻译分行", "歌詞翻譯分行", "Split Translated Lyrics", "翻訳歌詞を改行表示", "번역 가사 줄바꿈", "Séparer traductions", "Übersetzungen trennen", "Разделять переводы"}},
    {{"智能分行", "智慧分行", "Smart Line Split", "スマート改行", "스마트 줄바꿈", "Découpage intelligent", "Intelligente Trennung", "Умное разделение"}},
    {{"优先将当前系统语言作为主语言", "優先將目前系統語言作為主語言", "Prioritize System Language", "システム言語を優先表示", "시스템 언어 우선 표시", "Langue système en premier", "Systemsprache bevorzugen", "Приоритет языка системы"}},
    {{"关闭后，将按照歌词内不同语言实际先后顺序显示。", "關閉後，將按照歌詞內不同語言實際先後順序顯示。", "When off, lyrics follow their original order in the file.", "オフの場合、ファイル内の記述順で表示されます。", "끄면 가사 파일의 원래 순서대로 표시됩니다.", "Sinon, ordre d'origine du fichier.", "Sonst Originalreihenfolge der Datei.", "Иначе — исходный порядок строк."}},
    {{"使副语言文字大小小于主语言文字", "使副語言文字大小小於主語言文字", "Smaller Secondary Language", "副言語の文字を小さく表示", "보조 언어 글씨 작게", "Sous-langue plus petite", "Zweitsprache kleiner", "Уменьшать доп. язык"}},
    {{"从存储卡导入图标包", "從記憶卡匯入圖示包", "Import Icon Pack from SD", "SD カードから読込", "SD 카드에서 가져오기", "Importer depuis SD", "Von SD importieren", "Импорт с SD-карты"}},
    {{"未检测到内置图标包", "未偵測到內建圖示包", "No built-in icon packs", "内蔵アイコンパックなし", "기본 아이콘 팩 없음", "Aucun pack intégré", "Keine Pakete gefunden", "Нет пакетов иконок"}},
    {{"开启后对桌面背景做高斯模糊，让桌面图标和小组件更清晰。", "開啟後對桌面背景做高斯模糊，讓桌面圖示和小工具更清晰。", "Apply Gaussian blur to desktop wallpaper for clearer icons.", "壁紙にぼかしを適用してアイコンを見やすくします。", "배경화면을 흐리게 하여 아이콘을 선명하게 표시합니다.", "Floute le fond d'écran pour plus de lisibilité.", "Zeichnet den Hintergrund weich für klarere Symbole.", "Размытие обоев для лучшей читаемости."}},
    {{"开启后隐藏桌面图标下方的应用名称，呈现更简洁的桌面视觉。", "開啟後隱藏桌面圖示下方的應用名稱，呈現更簡潔的桌面視覺。", "Hide app labels under desktop icons for a minimal look.", "ホーム画面のアプリ名を非表示にします。", "홈 화면 아이콘 아래 앱 이름을 숨깁니다.", "Masquer le nom des apps sur l'accueil.", "App-Namen auf dem Startbildschirm ausblenden.", "Скрыть подписи иконок на рабочем столе."}},

    /* ---- Time, USB, Persistence, Developer Options ---- */
    {{"网络自动校时", "網路自動校時", "Network Time Sync", "ネットワーク時刻同期", "네트워크 시간 동기화", "Synchro heure réseau", "Netzwerkzeit", "Сетевое время"}},
    {{"自动网络校时", "自動網路校時", "Auto Time Sync (NTP)", "自動時刻同期 (NTP)", "자동 시간 동기화", "Heure automatique", "Automatische Zeit", "Автосинхр. времени"}},
    {{"立即网络校时", "立即網路校時", "Sync Now", "今すぐ同期", "지금 동기화", "Synchroniser", "Jetzt synchronisieren", "Синхронизировать"}},
    {{"校准", "校準", "Sync", "同期", "동기화", "Sync", "Sync", "Синхр."}},
    {{"时间与时区", "時間與時區", "Time & Timezone", "時刻とタイムゾーン", "시간 및 시간대", "Heure et fuseau", "Zeit & Zeitzone", "Время и часовой пояс"}},
    {{"手动设置日期与时间", "手動設定日期與時間", "Set Date & Time", "日時を手動設定", "날짜 및 시간 설정", "Régler date et heure", "Datum & Zeit einstellen", "Установить вручную"}},
    {{"设置日期与时间", "設定日期與時間", "Set Date & Time", "日時設定", "날짜 및 시간 설정", "Date et heure", "Datum & Zeit", "Дата и время"}},
    {{"选择时区", "選擇時區", "Select Timezone", "タイムゾーン選択", "시간대 선택", "Choisir le fuseau", "Zeitzone wählen", "Выбор часового пояса"}},
    {{"保存并应用", "儲存並套用", "Save & Apply", "保存して適用", "저장 및 적용", "Enregistrer", "Speichern", "Сохранить"}},
    {{"切换 USB 声卡时，MTP 文件传输会暂时中断。", "切換 USB 音效卡時，MTP 檔案傳輸會暫時中斷。", "MTP transfer pauses briefly while switching USB DAC mode.", "USB DAC 切替中は MTP 転送が一時中断されます。", "USB DAC 전환 시 MTP 파일 전송이 잠시 중단됩니다.", "Le transfert MTP s'interrompt lors du basculement DAC.", "MTP wird beim Umschalten des USB-DAC kurz unterbrochen.", "При переключении USB ЦАП передача MTP прерывается."}},
    {{"更改采样率将在下次重新启用 USB 声卡时生效。", "更改取樣率將在下次重新啟用 USB 音效卡時生效。", "Sample rate applies next time USB DAC is enabled.", "サンプルレートは次回 USB DAC 有効化時に反映されます。", "샘플레이트는 다음 USB DAC 활성화 시 적용됩니다.", "Appliqué au prochain démarrage du DAC USB.", "Wird beim nächsten Aktivieren des USB-DAC wirksam.", "Применится при следующем включении USB ЦАП."}},
    {{"暂无已注册的应用缓存项", "暫無已註冊的應用快取項", "No registered app caches", "登録されたキャッシュ項目なし", "등록된 앱 캐시 없음", "Aucun cache enregistré", "Keine App-Caches", "Нет кэшей приложений"}},
    {{"已安装的应用可在此统一注册并管理离线缓存、数据上限与清理。", "已安裝的應用可在此統一註冊並管理離線快取、資料上限與清理。", "Installed apps register their offline caches and limits here.", "各アプリのキャッシュ容量や上限をここで一括管理できます。", "설치된 앱의 오프라인 캐시와 용량 한도를 관리합니다.", "Gérez ici le cache hors ligne des applications.", "Verwalten Sie hier Offline-Caches und Limits der Apps.", "Управление кэшем и лимитами приложений."}},
    {{"缓存占用", "快取佔用", "Cache Usage", "キャッシュ使用量", "캐시 사용량", "Utilisation du cache", "Cache-Belegung", "Размер кэша"}},
    {{"当前暂无缓存", "目前暫無快取", "No cached data", "キャッシュはありません", "캐시된 데이터 없음", "Aucune donnée en cache", "Keine Daten im Cache", "Кэш пуст"}},
    {{"清空缓存", "清空快取", "Clear Cache", "キャッシュ削除", "캐시 삭제", "Vider le cache", "Cache leeren", "Очистить"}},
    {{"开启懒加载", "開啟懶載入", "Enable Lazy Loading", "遅延読み込みを有効化", "지연 로딩 사용", "Chargement différé", "Lazy Loading aktivieren", "Отложенная загрузка"}},
    {{"开启预加载", "開啟預載入", "Enable Prefetch", "先読みを有効化", "미리 로드 사용", "Préchargement", "Vorabladen aktivieren", "Предзагрузка"}},
    {{"预加载行数", "預載入行數", "Prefetch Rows", "先読み行数", "미리 로드할 행 수", "Lignes préchargées", "Vorab-Zeilen", "Строк предзагрузки"}},
    {{"预加载将预先加载滚动时即将显示的封面图片。", "預載入將預先載入滾動時即將顯示的封面圖片。", "Preloads upcoming album covers while scrolling.", "スクロール時に表示予定のジャケットを先読みします。", "스크롤 시 곧 표시될 앨범 커버를 미리 불러옵니다.", "Précharge les pochettes à venir lors du défilement.", "Lädt kommende Cover beim Scrollen vorab.", "Заранее загружает обложки при прокрутке."}},
    {{"名称封面可视化", "名稱封面視覺化", "Color Initial Placeholders", "頭文字カバー表示", "이름 이니셜 커버", "Pochettes initiales", "Initialen-Cover", "Обложки с буквами"}},
    {{"显示帧率与内存占用", "顯示幀率與記憶體佔用", "Show Perf Overlay HUD", "パフォーマンス HUD を表示", "성능 오버레이 HUD 표시", "Afficher HUD performances", "Leistungs-HUD anzeigen", "Показывать HUD ресурсов"}},
    {{"保留最近使用应用的界面数量", "保留最近使用應用的介面數量", "Keep-Alive Recent Apps", "最近使ったアプリの保持数", "최근 앱 유지 개수", "Apps récentes en mémoire", "Aktive letzte Apps", "Фоновые приложения"}},
    {{"立即释放后台缓存界面", "立即釋放後台快取介面", "Release Background Apps Now", "バックグラウンド UI を解放", "백그라운드 앱 즉시 해제", "Libérer les apps en cache", "Hintergrund-Apps freigeben", "Освободить фоновые UI"}},
    {{"开启 ADB", "開啟 ADB", "Enable ADB", "ADB を有効化", "ADB 사용", "Activer ADB", "ADB aktivieren", "Включить ADB"}},
    {{"当前状态", "目前狀態", "Current Status", "現在の状態", "현재 상태", "État actuel", "Aktueller Status", "Текущее состояние"}},
    {{"合并式控制中心", "合併式控制中心", "Merged Control Center", "統合コントロールセンター", "통합 제어 센터", "Centre unifié", "Kombiniertes Zentrum", "Объединённый центр"}},
    {{"分离式控制中心", "分離式控制中心", "Split Control Center", "分離コントロールセンター", "분리 제어 센터", "Centre séparé", "Getrenntes Zentrum", "Раздельный центр"}},
    {{"启用", "啟用", "Enable", "有効", "사용", "Activer", "Aktivieren", "Включить"}},
    {{"启用汉语拼音排序", "啟用漢語拼音排序", "Pinyin Sort for CJK", "ピンイン順で並び替え", "병음 순 정렬", "Tri Pinyin", "Pinyin-Sortierung", "Сортировка Пиньинь"}},
    {{"精准搜索", "精準搜尋", "Exact Word Search", "完全一致検索", "정확한 단어 검색", "Recherche exacte", "Exakte Suche", "Точный поиск"}},
    {{"启用汉语首字母搜索", "啟用漢語首字母搜尋", "Pinyin Initials Search", "頭文字検索を有効化", "초성/병음 검색", "Recherche par initiales", "Initialen-Suche", "Поиск по инициалам"}},
    {{"启用歌手拆分", "啟用歌手拆分", "Split Multi-Artists", "複数アーティストを分割", "다중 아티스트 분리", "Séparer les artistes", "Künstler trennen", "Разделять артистов"}},
    {{"AirPlay 接收", "AirPlay 接收", "AirPlay Receiver", "AirPlay 受信", "AirPlay 수신", "Récepteur AirPlay", "AirPlay-Empfänger", "Приёмник AirPlay"}},
    {{"DLNA 接收", "DLNA 接收", "DLNA Receiver", "DLNA 受信", "DLNA 수신", "Récepteur DLNA", "DLNA-Empfänger", "Приёмник DLNA"}},
    {{"中央经典", "中央經典", "Center Classic", "中央クラシック", "중앙 클래식", "Centre classique", "Mitte Klassisch", "По центру"}},
    {{"中央轻盈", "中央輕盈", "Center Light", "中央ライト", "중앙 라이트", "Centre léger", "Mitte Leicht", "Лёгкий"}},
    {{"中央双行", "中央雙行", "Center Stacked", "中央2段", "중앙 2줄", "Centre empilé", "Mitte Zweizeilig", "В две строки"}},
    {{"左下极简", "左下極簡", "Bottom Left", "左下ミニマル", "좌측 하단", "Bas gauche", "Unten links", "Слева внизу"}},
    {{"蓝牙DAC歌词缓存", "藍牙DAC歌詞快取", "BT DAC Lyrics Cache", "BT DAC 歌詞キャッシュ", "BT DAC 가사 캐시", "Cache paroles BT DAC", "BT-DAC Liedtext-Cache", "Кэш текстов BT ЦАП"}},
    {{"商店图标缓存", "商店圖示快取", "Store Icon Cache", "ストアアイコンキャッシュ", "스토어 아이콘 캐시", "Cache icônes Store", "Store-Icon-Cache", "Кэш иконок магазина"}},
    {{"温度", "溫度", "Overall Temp", "音色の温かみ", "음색 온도", "Température", "Klangwärme", "Температура"}},
    {{"低音下潜", "低音下潛", "Bass Extension", "低音の伸び", "저음 확장", "Extension basses", "Basstiefe", "Глубина баса"}},
    {{"低音质感", "低音質感", "Bass Texture", "低音の質感", "저음 질감", "Texture basses", "Basstextur", "Текстура баса"}},
    {{"厚度", "厚度", "Note Thickness", "音の厚み", "음의 두께", "Épaisseur", "Klangfülle", "Плотность"}},
    {{"人声位置", "人聲位置", "Vocals", "ボーカル距離", "보컬 위치", "Voix", "Gesang", "Вокал"}},
    {{"女声泛音", "女聲泛音", "Female Overtones", "女性ボーカル倍音", "여성 보컬 배음", "Harmoniques", "Obertöne", "Обертоны"}},
    {{"低频齿音", "低頻齒音", "Sibilance LF", "サ行(低域)", "저역 치찰음", "Sibilance BF", "Zischlaute LF", "Сибилянты НЧ"}},
    {{"高频齿音", "高頻齒音", "Sibilance HF", "サ行(高域)", "고역 치찰음", "Sibilance HF", "Zischlaute HF", "Сибилянты ВЧ"}},
    {{"瞬态冲击", "瞬態衝擊", "Impulse Response", "トランジェント", "과도 응답", "Impulsion", "Impulsantwort", "Атака"}},
    {{"空气感", "空氣感", "Air", "空気感", "공간감", "Air", "Luftigkeit", "Воздушность"}},
    {{"延迟角度", "延遲角度", "Feed Angle", "遅延角度", "지연 각도", "Angle", "Winkel", "Угол"}},
    {{"频率", "頻率", "Frequency", "周波数", "주파수", "Fréquence", "Frequenz", "Частота"}},
    {{"Q 值", "Q 值", "Q Factor", "Q 値", "Q 값", "Facteur Q", "Q-Faktor", "Добротность Q"}},
    {{"前置增益", "前置增益", "Preamp", "プリアンプ", "프리앰프", "Préampli", "Vorverstärker", "Предусиление"}},
    {{"横向平滑切换", "橫向平滑切換", "Horizontal Smooth", "横スライド", "가로 부드러운 전환", "Glissement horizontal", "Horizontal sanft", "Горизонтально"}},
    {{"纵向弹性切换", "縱向彈性切換", "Vertical Elastic", "縦スライド", "세로 탄성 전환", "Glissement vertical", "Vertikal elastisch", "Вертикально"}},
    {{"无过渡动画", "無過渡動畫", "No Animation", "アニメーションなし", "애니메이션 없음", "Sans animation", "Keine Animation", "Без анимации"}},

    /* ---- Audio FX / EQ / PEQ / MSEB 2nd-Level Pages ---- */
    {{"平直", "平直", "Flat", "フラット", "플랫", "Plat", "Linear", "Ровный"}},
    {{"流行", "流行", "Pop", "ポップ", "팝", "Pop", "Pop", "Поп"}},
    {{"摇滚", "搖滾", "Rock", "ロック", "록", "Rock", "Rock", "Рок"}},
    {{"爵士", "爵士", "Jazz", "ジャズ", "재즈", "Jazz", "Jazz", "Джаз"}},
    {{"古典", "古典", "Classical", "クラシック", "클래식", "Classique", "Klassik", "Классика"}},
    {{"人声", "人聲", "Vocal", "ボーカル", "보컬", "Vocal", "Gesang", "Вокал"}},
    {{"低音增强", "低音增強", "Bass Boost", "低音強調", "저음 강화", "Basses +", "Bass-Boost", "Усиление баса"}},
    {{"高音增强", "高音增強", "Treble Boost", "高音強調", "고음 강화", "Aigus +", "Höhen-Boost", "Усиление ВЧ"}},
    {{"自定义", "自訂", "Custom", "カスタム", "사용자 지정", "Personnalisé", "Benutzerdef.", "Свой"}},
    {{"音色引擎", "音色引擎", "Tone Engine", "トーンエンジン", "톤 엔진", "Moteur sonore", "Klang-Engine", "Звуковой движок"}},
    {{"图形 EQ", "圖形 EQ", "Graphic EQ", "グラフィック EQ", "그래픽 EQ", "EQ graphique", "Grafik-EQ", "Графич. EQ"}},
    {{"参数 PEQ", "參數 PEQ", "Parametric PEQ", "パラメトリック PEQ", "파라메트릭 PEQ", "PEQ param.", "Parametr. PEQ", "Парам. PEQ"}},
    {{"无延迟", "無延遲", "No Delay", "遅延なし", "지연 없음", "Sans délai", "Ohne Verz.", "Без задержки"}},
    {{"低架", "低架", "Low Shelf", "ローシェルフ", "로우 쉘프", "Plateau BF", "Low-Shelf", "НЧ-полка"}},
    {{"高架", "高架", "High Shelf", "ハイシェルフ", "하이 쉘프", "Plateau HF", "High-Shelf", "ВЧ-полка"}},
    {{"峰值", "峰值", "Peak", "ピーク", "피크", "Crête", "Peak", "Пик"}},
    {{"频段", "頻段", "Band", "バンド", "밴드", "Bande", "Band", "Полоса"}},
    {{"参数均衡 PEQ", "參數均衡 PEQ", "Parametric EQ", "パラメトリック EQ", "파라메트릭 EQ", "PEQ paramétrique", "Parametrischer EQ", "Параметрич. EQ"}},
    {{"前级增益", "前級增益", "Preamp", "プリアンプ", "프리앰프", "Préampli", "Vorverstärker", "Предусиление"}},
    {{"选择频段", "選擇頻段", "Select Band", "バンドを選択", "밴드 선택", "Choisir une bande", "Band wählen", "Выбор полосы"}},
    {{"增益", "增益", "Gain", "ゲイン", "게인", "Gain", "Verstärkung", "Усиление"}},
    {{"MSEB 音色调节", "MSEB 音色調節", "MSEB Tone Tuning", "MSEB トーン調整", "MSEB 음색 튜닝", "Réglage MSEB", "MSEB-Klangtuning", "Настройка MSEB"}},
    {{"每项 -100 ~ +100，调整时自动切换到 MSEB 引擎", "每項 -100 ~ +100，調整時自動切換到 MSEB 引擎", "Range -100 to +100; adjusting switches to MSEB engine", "各項目 -100〜+100、調整すると自動で MSEB へ切替", "각 항목 -100~+100, 조정 시 MSEB 엔진으로 자동 전환", "Plage -100 à +100 ; bascule automatiquement sur MSEB", "Bereich -100 bis +100; wechselt automatisch zu MSEB", "От -100 до +100; переключит движок на MSEB"}},
    {{"曲目开始/结束与暂停恢复平滑过渡", "曲目開始/結束與暫停恢復平滑過渡", "Smooth fades on track start, end, and pause/resume", "再生開始・終了・一時停止を滑らかにフェード", "재생 시작/종료 및 일시정지 시 부드러운 페이드", "Fondu fluide au début, à la fin et en pause", "Sanftes Ein-/Ausblenden bei Start, Ende & Pause", "Плавные переходы при старте, паузе и смене трека"}},
    {{"近似音箱串扰，减轻耳机听感疲劳", "近似音箱串擾，減輕耳機聽感疲勞", "Speaker-like crossfeed to reduce headphone fatigue", "スピーカーに近い定位でヘッドホン疲れを軽減", "스피커 같은 크로스피드로 청취 피로 감소", "Diaphonie naturelle réduisant la fatigue auditive", "Lautsprecher-Crossfeed gegen Hörermüdung", "Имитация АС для снижения усталости в наушниках"}},
    {{"0% 单声道 · 100% 原始 · 200% 加宽", "0% 單聲道 · 100% 原始 · 200% 加寬", "0% Mono · 100% Original · 200% Wide", "0% モノラル・100% 標準・200% ワイド", "0% 모노 · 100% 원본 · 200% 확장", "0% Mono · 100% Original · 200% Large", "0% Mono · 100% Original · 200% Breit", "0% Моно · 100% Оригинал · 200% Широко"}},
    {{"延时对侧信号扩展声场", "延時對側信號擴展聲場", "Delay opposite channel to expand soundstage", "対側チャンネルの遅延で音場を拡大", "반대 채널 지연으로 음장 확장", "Retarde le canal opposé pour élargir la scène", "Verzögert Gegenkanal für breitere Bühne", "Задержка канала для расширения сцены"}},
    {{"提取低频并生成谐波，小单元也有低频感", "提取低頻並生成諧波，小單元也有低頻感", "Psychoacoustic bass harmonics for compact drivers", "倍音生成で小型ドライバーでも豊かな低音感", "배음 생성으로 소형 드라이버에도 풍부한 저음감", "Harmoniques de basses pour petits transducteurs", "Psychoakustische Bass-Obertöne für kleine Treiber", "Психоакустические гармоники баса"}},
    {{"削减 3 kHz / 8.5 kHz 刺耳能量", "削減 3 kHz / 8.5 kHz 刺耳能量", "Softens harsh 3 kHz / 8.5 kHz ear fatigue peaks", "耳に刺さる 3 kHz / 8.5 kHz 帯域を緩和", "귀에 거슬리는 3 kHz / 8.5 kHz 대역 완화", "Atténue les pics agressifs à 3 kHz / 8,5 kHz", "Mildert scharfe Spitzen bei 3 kHz / 8,5 kHz", "Смягчает резкие пики 3 и 8,5 кГц"}},
    {{"把左声道经过低通滤波与轻微延迟后的信号混入右声道，减少头中效应。", "把左聲道經過低通濾波與輕微延遲後的信號混入右聲道，減少頭中效應。", "Blends low-passed, slightly delayed cross-channel audio to reduce in-head localization.", "ローパスと微小遅延を加えた信号を対側へ混ぜ、頭内定位を軽減します。", "저역 통과 및 미세 지연된 반대 채널 신호를 혼합해 두내 정위를 줄입니다.", "Mélange un signal filtré et légèrement retardé entre canaux pour réduire la fatigue.", "Mischt tiefpassgefilterte, leicht verzögerte Kanalsignale gegen Im-Kopf-Lokalisation.", "Подмешивает задержанный отфильтрованный сигнал каналов для естественной сцены."}},
    {{"延时对侧信号以拓展声场", "延時對側信號以拓展聲場", "Applies a subtle Haas delay to widen the perceived soundstage.", "対側チャンネルに微小なハース遅延を加えて音場を広げます。", "반대 채널에 미세 지연을 적용해 음장을 넓힙니다.", "Applique un léger délai Haas pour élargir la scène sonore.", "Fügt eine dezente Haas-Verzögerung zur Bühnenerweiterung hinzu.", "Добавляет задержку Хааса для расширения звуковой сцены."}},
    {{"通过提取低频并生成谐波泛音，提升低音可辨识度。可能引入谐波染色与中频掩蔽", "透過提取低頻並生成諧波泛音，提升低音可辨識度。可能引入諧波染色與中頻遮蔽", "Synthesizes bass harmonics for richer perceived lows. May add mild warmth or midrange coloration.", "低域から倍音を生成し低音の聴感上の存在感を高めます。若干の音色変化が生じる場合があります。", "저역 배음을 생성해 저음 인지를 높입니다. 약간의 음색 착색이 생길 수 있습니다.", "Synthétise des harmoniques graves pour plus d'impact. Peut colorer légèrement les médiums.", "Erzeugt Bass-Obertöne für satteren Tiefbass. Kann leichte Färbung verursachen.", "Синтезирует гармоники баса для выразительности низов. Возможна лёгкая окраска."}},
    {{"削减特定频率的声音以减少刺激。", "削減特定頻率的聲音以減少刺激。", "Gently attenuates fatiguing upper-mid and treble frequencies for long listening sessions.", "聴き疲れしやすい高域の刺激を穏やかに抑えます。", "피로감을 주는 특정 고역 주파수를 부드럽게 감쇠합니다.", "Atténue doucement les fréquences fatigantes pour une écoute prolongée.", "Senkt ermüdende Frequenzen für längeres Hören sanft ab.", "Мягко ослабляет утомляющие частоты при долгом прослушивании."}},
    {{"前置增益 (Preamp)", "前置增益 (Preamp)", "Preamp Gain", "プリアンプ", "프리앰프 게인", "Préampli", "Vorverstärkung", "Предусиление"}},
    {{"无标签曲目补偿", "無標籤曲目補償", "Untagged Track Gain", "タグなし曲の補正", "태그 없는 곡 보정", "Pistes sans tag", "Ohne Tags", "Без тегов"}},
    {{"依据 ReplayGain 与 Opus R128 响度元数据，在 PCM 数字链路前端执行高精度浮点电平匹配，抚平不同曲目与专辑间的响度落差，同时保留原始硬件音量级。", "依據 ReplayGain 與 Opus R128 響度中繼資料，在 PCM 數位鏈路前端執行高精度浮點電平匹配，撫平不同曲目與專輯間的響度落差，同時保留原始硬體音量級。", "Applies high-precision float DSP gain from ReplayGain / Opus R128 metadata before DAC output, keeping loudness consistent while preserving hardware volume.", "ReplayGain / Opus R128 メタデータに基づき PCM 段で高精度に音量を均一化し、ハードウェア音量を保ちます。", "ReplayGain 및 Opus R128 메타데이터를 기반으로 PCM 단계에서 음량을 균일하게 맞춥니다.", "Ajuste précisément le niveau PCM selon ReplayGain / Opus R128 tout en gardant le volume matériel.", "Gleicht Lautstärke per ReplayGain / Opus R128 im PCM-Signal präzise an.", "Выравнивает громкость в PCM по метаданным ReplayGain / Opus R128."}},
    {{"仅显示当前已接入的输出通路，切换设备时保持音频流无缝衔接；外接 USB DAC 与蓝牙音频独立应用软件音量控制。", "僅顯示目前已經接入的輸出通路，切換裝置時保持音訊流無縫銜接；外接 USB DAC 與藍牙音訊獨立套用軟體音量控制。", "Only connected outputs are shown. Switching keeps playback seamless; USB DAC and Bluetooth use independent software volume.", "接続中の出力経路のみ表示されます。切替時も途切れず、USB DAC と Bluetooth は独立した音量で制御されます。", "현재 연결된 출력만 표시됩니다. 전환 시 재생이 끊기지 않으며 USB DAC 및 블루투스는 별도 볼륨이 적용됩니다.", "Seules les sorties connectées s'affichent ; USB DAC et Bluetooth disposent d'un volume indépendant.", "Nur verbundene Ausgänge werden angezeigt; USB-DAC und Bluetooth nutzen eigene Lautstärkeregelung.", "Показаны только активные выходы; для USB ЦАП и Bluetooth действует отдельная громкость."}},

    /* ---- Wi-Fi Detail Sheet & Status ---- */
    {{"安全类型", "安全類型", "Security", "セキュリティ", "보안", "Sécurité", "Sicherheit", "Защита"}},
    {{"IP 地址", "IP 位址", "IP Address", "IP アドレス", "IP 주소", "Adresse IP", "IP-Adresse", "IP-адрес"}},
    {{"开放网络", "開放網路", "Open Network", "オープン", "개방형 네트워크", "Réseau ouvert", "Offenes Netz", "Открытая сеть"}},
    {{"加密网络", "加密網路", "Secured", "暗号化", "보안 네트워크", "Sécurisé", "Verschlüsselt", "Защищённая"}},
    {{"已保存", "已儲存", "Saved", "保存済み", "저장됨", "Enregistré", "Gespeichert", "Сохранено"}},
    {{"断开连接", "中斷連線", "Disconnect", "切断", "연결 해제", "Déconnecter", "Trennen", "Отключить"}},
    {{"正在搜索附近无线网络…", "正在搜尋附近無線網路…", "Scanning nearby networks…", "周辺のネットワークを検索中…", "주변 네트워크 검색 중…", "Recherche des réseaux…", "Suche nach Netzwerken…", "Поиск сетей…"}},
    {{"正在扫描附近网络…", "正在掃描附近網路…", "Scanning nearby networks…", "周辺ネットワークをスキャン中…", "주변 네트워크 스캔 중…", "Analyse des réseaux…", "Netzwerke werden gesucht…", "Сканирование сетей…"}},
    {{"点击“刷新搜索”查找附近无线网络", "點擊「重新整理搜尋」尋找附近無線網路", "Tap Refresh to scan nearby Wi-Fi networks", "「更新」をタップして周辺の Wi-Fi を検索", "새로고침을 눌러 주변 Wi-Fi 검색", "Appuyez sur Actualiser pour rechercher", "Zum Suchen auf Aktualisieren tippen", "Нажмите «Обновить» для поиска Wi-Fi"}},
    {{"已开启 WLAN", "已開啟 WLAN", "Wi-Fi Enabled", "Wi-Fi オン", "Wi-Fi 켜짐", "Wi-Fi activé", "WLAN aktiviert", "Wi-Fi включён"}},
    {{"WLAN 已关闭", "WLAN 已關閉", "Wi-Fi Off", "Wi-Fi オフ", "Wi-Fi 꺼짐", "Wi-Fi désactivé", "WLAN aus", "Wi-Fi выключен"}},
    {{"正在搜索…", "正在搜尋…", "Scanning…", "検索中…", "검색 중…", "Recherche…", "Suche…", "Поиск…"}},
    {{"正在搜索附近蓝牙设备…", "正在搜尋附近藍牙裝置…", "Scanning nearby Bluetooth devices…", "周辺の Bluetooth 機器を検索中…", "주변 블루투스 기기 검색 중…", "Recherche d'appareils Bluetooth…", "Suche Bluetooth-Geräte…", "Поиск устройств Bluetooth…"}},
    {{"点击“刷新搜索”查找附近设备", "點擊「重新整理搜尋」尋找附近裝置", "Tap Refresh to scan nearby devices", "「更新」をタップして周辺機器を検索", "새로고침을 눌러 주변 기기 검색", "Appuyez sur Actualiser pour rechercher", "Zum Suchen auf Aktualisieren tippen", "Нажмите «Обновить» для поиска"}},

    /* ---- Date & Time + Manual Date/Time ---- */
    {{"网络自动校时", "網路自動校時", "Automatic Time Sync", "自動時刻同期", "자동 시간 동기화", "Synchronisation auto", "Automatische Zeitsync.", "Автосинхронизация"}},
    {{"时间与时区", "時間與時區", "Time & Time Zone", "時刻とタイムゾーン", "시간 및 시간대", "Heure et fuseau", "Zeit & Zeitzone", "Время и пояс"}},
    {{"设置日期与时间", "設定日期與時間", "Set Date & Time", "日付と時刻を設定", "날짜 및 시간 설정", "Régler date et heure", "Datum & Zeit einstellen", "Настройка времени"}},
    {{"年份", "年份", "Year", "年", "연도", "Année", "Jahr", "Год"}},
    {{"月份", "月份", "Month", "月", "월", "Mois", "Monat", "Месяц"}},
    {{"日期", "日期", "Day", "日", "일", "Jour", "Tag", "День"}},
    {{"小时", "小時", "Hour", "時", "시", "Heure", "Stunde", "Часы"}},
    {{"分钟", "分鐘", "Minute", "分", "분", "Minute", "Minute", "Минуты"}},
    {{"周日", "週日", "Sun", "日", "일", "Dim", "So", "Вс"}},
    {{"周一", "週一", "Mon", "月", "월", "Lun", "Mo", "Пн"}},
    {{"周二", "週二", "Tue", "火", "화", "Mar", "Di", "Вт"}},
    {{"周三", "週三", "Wed", "水", "수", "Mer", "Mi", "Ср"}},
    {{"周四", "週四", "Thu", "木", "목", "Jeu", "Do", "Чт"}},
    {{"周五", "週五", "Fri", "金", "금", "Ven", "Fr", "Пт"}},
    {{"周六", "週六", "Sat", "土", "토", "Sam", "Sa", "Сб"}},
    {{"等待校准时间", "等待校準時間", "Waiting for time sync", "時刻同期を待機中", "시간 동기화 대기 중", "En attente de synchro", "Warte auf Zeitsync.", "Ожидание синхр."}},
    {{"等待校时", "等待校時", "Syncing time", "時刻同期待ち", "동기화 대기", "Synchro…", "Synchronisiere", "Синхр…"}},
    {{"尚未进行网络校时", "尚未進行網路校時", "Not synced yet", "未同期", "아직 동기화되지 않음", "Pas encore synchronisé", "Noch nicht synchronisiert", "Ещё не синхронизировано"}},
    {{"网络校时成功", "網路校時成功", "Time synced via NTP", "時刻を同期しました", "네트워크 시간 동기화 완료", "Heure synchronisée", "Zeit synchronisiert", "Время синхронизировано"}},
    {{"网络校时失败，请检查 WLAN", "網路校時失敗，請檢查 WLAN", "Sync failed, check Wi-Fi", "同期失敗、Wi-Fi を確認", "동기화 실패, Wi-Fi 확인", "Échec, vérifiez le Wi-Fi", "Sync fehlgeschlagen", "Ошибка, проверьте Wi-Fi"}},
    {{"点击手动设定系统日期与时间", "點擊手動設定系統日期與時間", "Tap to set date and time manually", "タップして手動で設定", "탭하여 수동 설정", "Appuyer pour régler manuellement", "Tippen für manuelle Einstellung", "Нажмите для ручной настройки"}},
    {{"连接 WLAN 后自动通过 NTP 服务器校准时间，并同步写入设备硬件时钟。", "連接 WLAN 後自動透過 NTP 伺服器校準時間，並同步寫入裝置硬體時鐘。", "Automatically syncs time via NTP when connected to Wi-Fi and updates the hardware RTC.", "Wi-Fi 接続時に NTP サーバーから自動で時刻を同期し、RTC へ反映します。", "Wi-Fi 연결 시 NTP 서버로 시간을 자동 동기화하고 RTC에 저장합니다.", "Synchronise automatiquement l'heure via NTP en Wi-Fi et met à jour l'horloge matérielle.", "Synchronisiert die Uhrzeit über WLAN per NTP und aktualisiert die Hardware-Uhr.", "Автоматически синхронизирует время по NTP через Wi-Fi и обновляет RTC."}},
    {{"系统时间已保存", "系統時間已儲存", "System time saved", "時刻を保存しました", "시스템 시간 저장됨", "Heure enregistrée", "Systemzeit gespeichert", "Время сохранено"}},
    {{"设置时间失败", "設定時間失敗", "Failed to set time", "時刻の設定に失敗", "시간 설정 실패", "Échec du réglage", "Einstellung fehlgeschlagen", "Ошибка настройки времени"}},
    {{"提示：长按 + / − 可快速调整数值；保存手动时间将自动关闭网络自动校时。", "提示：長按 + / − 可快速調整數值；儲存手動時間將自動關閉網路自動校時。", "Tip: Hold + / − to adjust quickly. Saving manual time disables automatic NTP sync.", "ヒント：+ / − の長押しで素早く調整できます。手動保存すると自動同期はオフになります。", "팁: + / − 를 길게 눌러 빠르게 조정하세요. 수동 저장 시 자동 동기화가 꺼집니다.", "Astuce : maintenez + / − pour ajuster vite. L'enregistrement manuel désactive la synchro auto.", "Tipp: + / − gedrückt halten zum schnellen Ändern. Manuelles Speichern deaktiviert Auto-Sync.", "Совет: удерживайте + / − для быстрой прокрутки. Ручное сохранение отключит автосинхронизацию."}},

    /* ---- Developer Options & Transition & Cover Load & Keep-Alive ---- */
    {{"已关闭", "已關閉", "Off", "オフ", "꺼짐", "Désactivé", "Aus", "Выкл"}},
    {{"横向平滑滚动", "橫向平滑滾動", "Horizontal Smooth", "横スムーズスクロール", "가로 부드러운 전환", "Défilement horizontal", "Horizontal sanft", "Плавный сдвиг"}},
    {{"横向过渡", "橫向過渡", "Horizontal Slide", "横スライド", "가로 전환", "Transition horizontale", "Horizontaler Übergang", "Горизонтальный"}},
    {{"纵向过渡", "縱向過渡", "Vertical Slide", "縦スライド", "세로 전환", "Transition verticale", "Vertikaler Übergang", "Вертикальный"}},
    {{"当前优先 + 预加载（推荐）", "目前優先 + 預載入（推薦）", "Visible First + Prefetch", "表示中優先 + 先読み（推奨）", "현재 화면 우선 + 미리 불러오기", "Visible + préchargement", "Sichtbar + Vorladen", "Видимое + предзагрузка"}},
    {{"下方优先预加载", "下方優先預載入", "Lookahead First", "スクロール先を優先読み込み", "스크롤 방향 우선 불러오기", "Anticipation prioritaire", "Vorausschauend zuerst", "Упреждающая загрузка"}},
    {{"先出当前屏，空闲时按滚动方向预取", "先出目前畫面，空閒時按滾動方向預取", "Loads visible covers first, prefetches ahead while idle", "表示中のカバーを優先し、空き時間で先読み", "현재 화면을 먼저 로드하고 유휴 시 미리 불러옴", "Charge l'écran visible puis anticipe au repos", "Lädt sichtbare Cover zuerst, lädt dann voraus", "Сначала видимые обложки, затем предзагрузка"}},
    {{"按滚动方向先预取屏外若干行，再补当前屏", "按滾動方向先預取畫面外若干行，再補目前畫面", "Prefetches upcoming rows first, then fills current screen", "スクロール先の行を先に読み込み、現在画面を補完", "스크롤 방향의 행을 먼저 불러온 뒤 현재 화면 채움", "Précharge les lignes suivantes avant l'écran actuel", "Lädt kommende Zeilen zuerst, dann aktuellen Bereich", "Сначала следующие строки, затем текущий экран"}},
    {{"4 行", "4 行", "4 Rows", "4 行", "4줄", "4 lignes", "4 Zeilen", "4 строки"}},
    {{"8 行", "8 行", "8 Rows", "8 行", "8줄", "8 lignes", "8 Zeilen", "8 строк"}},
    {{"12 行", "12 行", "12 Rows", "12 行", "12줄", "12 lignes", "12 Zeilen", "12 строк"}},
    {{"懒加载允许等待滚动稳定后再加载封面内容。关闭懒加载会导致快速滑动时的性能降低。", "懶載入允許等待滾動穩定後再載入封面內容。關閉懶載入會導致快速滑動時的效能降低。", "Waits until scrolling settles before decoding covers. Turning this off may reduce smoothness while scrolling fast.", "スクロールが落ち着いてからカバーを読み込みます。オフにすると高速スクロール時の性能が低下する場合があります。", "스크롤이 멈춘 뒤 커버를 로드합니다. 끄면 빠른 스크롤 시 성능이 저하될 수 있습니다.", "Attend la fin du défilement avant de charger les pochettes. Désactiver réduit la fluidité.", "Wartet bis zum Scroll-Ende vor dem Laden der Cover. Deaktivieren kann die Leistung senken.", "Загружает обложки после остановки прокрутки. Отключение может снизить плавность."}},
    {{"开启后，未加载或缺少封面的曲目与专辑将以彩色渐变与首字可视化呈现；关闭后统一显示简约灰白占位封面。", "開啟後，未載入或缺少封面的曲目與專輯將以彩色漸層與首字視覺化呈現；關閉後統一顯示簡約灰白佔位封面。", "Shows colorful gradient monogram covers when artwork is missing; off shows a minimal gray placeholder.", "カバーがない曲やアルバムをカラフルな頭文字カードで表示します。オフ時はシンプルなグレー表示になります。", "커버가 없는 곡/앨범을 컬러 그라데이션 이니셜로 표시합니다. 끄면 심플한 회색 기본 커버를 표시합니다.", "Affiche des pochettes dégradées à initiales si l'image manque ; sinon un fond gris minimal.", "Zeigt farbige Initialen-Cover bei fehlendem Artwork; aus zeigt graue Platzhalter.", "Показывает цветные обложки с инициалами без арта; выкл. — серую заглушку."}},
    {{"开启后将在屏幕右上角以半透明浮窗实时显示当前帧率（FPS）、内存占用与后台应用进程信息。", "開啟後將在螢幕右上角以半透明浮窗即時顯示目前幀率（FPS）、記憶體佔用與後台應用進程資訊。", "Displays a translucent top-right HUD showing live FPS, memory usage, and cached background apps.", "画面右上の半透明オーバーレイに FPS・メモリ使用量・バックグラウンドアプリ数を表示します。", "화면 우측 상단 반투명 HUD에 실시간 FPS, 메모리 사용량 및 백그라운드 앱 정보를 표시합니다.", "Affiche en haut à droite un HUD translucide avec FPS, mémoire et apps en arrière-plan.", "Zeigt oben rechts ein transparentes HUD mit FPS, RAM und Hintergrund-Apps.", "Показывает полупрозрачный HUD справа сверху с FPS, памятью и фоновыми приложениями."}},
    {{"1 个", "1 個", "1", "1 個", "1개", "1", "1", "1"}},
    {{"2 个", "2 個", "2", "2 個", "2개", "2", "2", "2"}},
    {{"3 个", "3 個", "3", "3 個", "3개", "3", "3", "3"}},
    {{"4 个", "4 個", "4", "4 個", "4개", "4", "4", "4"}},
    {{"已缓存 %d 个后台应用", "已快取 %d 個後台應用", "Cached: %d background apps", "キャッシュ中：%d 個のアプリ", "캐시된 백그라운드 앱: %d개", "En cache : %d apps", "Im Cache: %d Apps", "В кэше: %d прилож."}},
    {{"内存 %d MB", "記憶體 %d MB", "RAM %d MB", "メモリ %d MB", "메모리 %d MB", "RAM %d Mo", "RAM %d MB", "ОЗУ %d МБ"}},
    {{"已清理全部后台界面缓存", "已清理全部後台介面快取", "Background app cache cleared", "バックグラウンドキャッシュを解放しました", "백그라운드 앱 캐시를 정리했습니다", "Cache des apps vidé", "Hintergrund-Cache geleert", "Кэш фоновых UI очищен"}},
    {{"返回桌面时将挂起并保留最近应用的页面与滚动位置，再次进入可秒开（默认 2 个，3–4 个可用于压力测试）。启动浏览器、模拟器或视频播放器等重内存应用时将自动清退后台缓存。", "返回桌面時將掛起並保留最近應用的頁面與滾動位置，再次進入可秒開（預設 2 個，3–4 個可用於壓力測試）。啟動瀏覽器、模擬器或影片播放器等重記憶體應用時將自動清退後台快取。", "Keeps recent app screens suspended for instant resume (default 2; 3–4 for stress testing). Heavy apps like browser, emulators, or video automatically evict cached apps.", "ホームへ戻る際に最近の画面とスクロール位置を保持し即座に復帰します（既定 2）。ブラウザやエミュレータ起動時は自動解放されます。", "홈으로 돌아갈 때 최근 앱 상태와 스크롤 위치를 유지합니다(기본 2개). 브라우저/에뮬레이터 실행 시 자동 해제됩니다.", "Garde les applis récentes en mémoire pour une reprise instantanée (2 par défaut). Les applis lourdes vident le cache.", "Hält letzte Apps für schnellen Wechsel im Speicher (Standard 2). Große Apps leeren den Cache automatisch.", "Сохраняет недавние экраны в памяти для быстрого возврата (по умолч. 2). Тяжёлые приложения очищают кэш."}},
    {{"开启后可通过 USB 连接电脑使用 adb 调试。ADB 开启期间会占用 USB 端口，USB OTG 外接存储暂不可用。", "開啟後可透過 USB 連接電腦使用 adb 除錯。ADB 開啟期間會佔用 USB 埠，USB OTG 外接儲存暫不可用。", "Allows USB debugging via adb from a computer. While ADB is enabled, USB OTG external storage is unavailable.", "PC と USB 接続して adb デバッグが可能です。ADB 有効中は USB OTG 外部ストレージを使用できません。", "PC와 USB로 연결하여 adb 디버깅을 사용합니다. ADB가 켜진 동안 USB OTG 저장소는 사용할 수 없습니다.", "Permet le débogage adb par USB. Le stockage USB OTG est indisponible tant qu'ADB est actif.", "Ermöglicht USB-Debugging per adb. Bei aktivem ADB ist USB-OTG-Speicher deaktiviert.", "Включает отладку по USB (adb). При активном ADB внешний USB OTG недоступен."}},
    {{"已在开发者选项中开启 ADB 调试，以下 USB 功能暂不可开启。", "已在開發人員選項中開啟 ADB 除錯，以下 USB 功能暫不可開啟。", "ADB debugging is active in Developer Options; these USB functions are temporarily disabled.", "開発者向けオプションで ADB が有効なため、以下の USB 機能は一時的に利用できません。", "개발자 옵션에서 ADB 디버깅이 켜져 있어 아래 USB 기능을 사용할 수 없습니다.", "Le débogage ADB est actif ; ces fonctions USB sont temporairement désactivées.", "ADB-Debugging ist aktiv; diese USB-Funktionen sind vorübergehend gesperrt.", "Отладка ADB активна; эти USB-функции временно недоступны."}},
    {{"开启后支持接入 FAT32 / exFAT 外接 U 盘与移动硬盘，挂载后可在「文件」中浏览。", "開啟後支援接入 FAT32 / exFAT 外接隨身碟與行動硬碟，掛載後可在「檔案」中瀏覽。", "Supports FAT32 / exFAT USB drives via OTG; browse mounted drives in Files.", "FAT32 / exFAT の USB メモリや外付け HDD に対応。マウント後は「ファイル」で閲覧できます。", "FAT32 / exFAT 외장 USB 드라이브를 지원하며, 마운트 후 파일 앱에서 탐색할 수 있습니다.", "Prend en charge les clés FAT32 / exFAT en OTG ; accessibles dans Fichiers.", "Unterstützt FAT32 / exFAT USB-Laufwerke via OTG; sichtbar in Dateien.", "Поддержка USB-накопителей FAT32 / exFAT через OTG (просмотр в «Файлах»)."}},
    {{"开启大容量存储后，根系统会直接卸载存储卡，并将其挂载到电脑上。此阶段操作系统会出现未知问题。", "開啟大容量儲存後，根系統會直接卸載記憶卡，並將其掛載到電腦上。此階段作業系統會出現未知問題。", "Enabling Mass Storage unmounts the SD card from the player and exposes it to your computer. Avoid operating the system until ejected.", "マスストレージを有効にすると SD カードがアンマウントされ PC へ接続されます。解除まで本体操作は控えてください。", "대용량 저장소를 켜면 SD 카드가 마운트 해제되어 PC에 연결됩니다. 해제 전까지 기기 조작을 피하세요.", "Le stockage de masse démonte la carte SD pour la connecter au PC. Évitez d'utiliser le lecteur pendant ce mode.", "Massenspeicher hängt die SD-Karte aus und verbindet sie mit dem PC. Gerät bis zum Auswerfen nicht nutzen.", "Режим накопителя отмонтирует карту памяти и подключит её к ПК. Не используйте плеер до извлечения."}},

    /* ---- Database / BT Codecs / More Connections / Personalize / Persistence Notes ---- */
    {{"对汉语首字母进行排序并混合到已有排序里。此选项会同时影响所有使用汉字的歌名（包括日语和韩语）。如果关闭，将按照 UTF 字符顺序默认排序。该选项可以与其他排序叠加作用。", "對漢語首字母進行排序並混合到已有排序裡。此選項會同時影響所有使用漢字的歌名（包括日語和韓語）。如果關閉，將按照 UTF 字元順序預設排序。該選項可以與其他排序疊加作用。", "Sorts CJK titles by Pinyin initials (also affects Kanji/Hanja). When off, sorts by default UTF order.", "漢字タイトルをピンイン頭文字順に並べて統合します（日本語・韓国語の漢字にも影響）。オフ時は標準の UTF 順です。", "한자 제목을 병음 초성 순으로 정렬합니다(일어/한국어 한자 포함). 끄면 기본 UTF 순으로 정렬됩니다.", "Trie les titres CJK par initiales Pinyin. Désactivé, utilise l'ordre UTF par défaut.", "Sortiert CJK-Titel nach Pinyin-Initialen. Aus nutzt Standard-UTF-Reihenfolge.", "Сортирует иероглифы по пиньиню; при отключении используется порядок UTF."}},
    {{"仅作用于英语的歌曲名。开启精准搜索后，除非单个词语与之完全匹配，否则不会显示结果。", "僅作用於英語的歌曲名。開啟精準搜尋後，除非單個詞語與之完全符合，否則不會顯示結果。", "Applies to English titles only. Requires whole-word matches to show results.", "英語の曲名のみ対象です。オンにすると単語が完全一致した場合のみ結果を表示します。", "영어 곡 제목에만 적용됩니다. 켜면 전체 단어가 일치할 때만 결과를 표시합니다.", "S'applique uniquement aux titres anglais : exige une correspondance exacte par mot.", "Gilt nur für englische Titel: erfordert exakte Wortübereinstimmung.", "Только для английских названий: требуется точное совпадение слова."}},
    {{"系统可通过内置的 Compás 主题解释器兼容 Compás 的 XML 主题。Compás 的主题一般存放在根目录的 Themes 文件夹，系统可自动读取。实际显示效果可能与官方效果存在差异。", "系統可透過內建的 Compás 主題解譯器相容 Compás 的 XML 主題。Compás 的主題一般存放在根目錄的 Themes 資料夾，系統可自動讀取。實際顯示效果可能與官方效果存在差異。", "Compatible with Compás XML themes placed in /Themes on the SD card via the built-in interpreter. Visual output may differ slightly from official firmware.", "内蔵の Compás インタプリタにより SD カード直下の Themes フォルダ内の XML テーマを読み込めます。公式と表示が異なる場合があります。", "내장 Compás 해석기를 통해 SD 카드 Themes 폴더의 XML 테마를 지원합니다. 실제 표시는 공식과 다를 수 있습니다.", "Compatible avec les thèmes XML Compás placés dans /Themes sur la carte SD. Le rendu peut légèrement différer.", "Kompatibel mit Compás-XML-Themes im Ordner /Themes. Darstellung kann leicht abweichen.", "Совместимость с XML-темами Compás из папки /Themes на карте памяти."}},
    {{"对相同时间戳包含多种语言的歌词，使用内置算法智能分行。此选项建议开启。", "對相同時間戳包含多種語言的歌詞，使用內建演算法智慧分行。此選項建議開啟。", "Automatically splits multi-language lyrics sharing the same timestamp onto separate lines. Recommended.", "同一タイムスタンプ内の多言語歌詞を自動で改行分割します（推奨）。", "동일 타임스탬프에 여러 언어가 섞인 가사를 자동으로 줄바꿈합니다(권장).", "Sépare automatiquement les paroles multilingues partageant le même horodatage. Recommandé.", "Trennt mehrsprachige Liedtexte mit gleichem Zeitstempel automatisch. Empfohlen.", "Автоматически разделяет многоязычные строки с одной меткой времени."}},
    {{"实际协议取决于耳机端的支持情况。SBC 始终启用，更改后请重新连接蓝牙设备生效。", "實際協定取決於耳機端的支援情況。SBC 始終啟用，變更後請重新連接藍牙裝置生效。", "Actual codec depends on headphone support. SBC is always enabled; reconnect after changes.", "実際のコーデックはイヤホン側の対応に依存します。SBC は常時有効で、変更後は再接続が必要です。", "실제 코덱은 이어폰 지원 여부에 따라 결정됩니다. SBC는 항상 켜지며 변경 후 재연결하세요.", "Le codec dépend du casque. SBC est toujours actif ; reconnectez après modification.", "Tatsächlicher Codec hängt vom Kopfhörer ab. SBC ist immer aktiv; danach neu verbinden.", "Кодек зависит от наушников. SBC всегда включён; переподключите устройство."}},
    {{"实际协议主要取决于手机端的发射情况。如果未在手机端开启“高音质”，可能无法握手较高的音质解码。", "實際協定主要取決於手機端的發射情況。如果未在手機端開啟「高音質」，可能無法握手較高的音質解碼。", "Actual codec depends on your phone's transmitter. Enable high-quality audio on your phone for LDAC/aptX.", "実際のコーデックはスマホ側の送信設定に依存します。高音質設定がオフだと高ビットレートで接続できません。", "실제 코덱은 휴대폰 송신 설정에 따라 다릅니다. 휴대폰에서 고음질 옵션을 켜야 합니다.", "Le codec dépend du téléphone. Activez l'audio haute qualité sur votre téléphone.", "Hängt vom Sender des Smartphones ab. Aktivieren Sie dort hochauflösendes Audio.", "Зависит от настроек телефона. Включите высокое качество звука на смартфоне."}},
    {{"AirPlay、DLNA 与蓝牙 DAC 可同时开启；任意音频源开始播放时自动接管输出，且不会覆盖本地播放队列。", "AirPlay、DLNA 與藍牙 DAC 可同時開啟；任意音訊來源開始播放時自動接管輸出，且不會覆蓋本機播放佇列。", "AirPlay, DLNA, and Bluetooth DAC can stay enabled together. Any active stream automatically takes over output without clearing your local queue.", "AirPlay・DLNA・Bluetooth DAC は同時にオンにできます。再生が始まったソースが自動で出力を引き継ぎ、ローカルキューは保持されます。", "AirPlay, DLNA, 블루투스 DAC를 동시에 켤 수 있으며 재생 시작 시 로컬 대기열을 유지한 채 출력을 자동 전환합니다.", "AirPlay, DLNA et DAC Bluetooth peuvent rester actifs ensemble sans effacer votre file locale.", "AirPlay, DLNA und Bluetooth-DAC können gleichzeitig aktiv sein, ohne die lokale Warteschlange zu löschen.", "AirPlay, DLNA и Bluetooth ЦАП могут работать одновременно, не очищая локальную очередь."}},
    {{"控制块与通知同页显示，继续下拉展开全屏控制中心", "控制塊與通知同頁顯示，繼續下拉展開全螢幕控制中心", "Controls and notifications on one page; pull further to expand full controls", "コントロールと通知を同一画面に表示し、さらに引き下げて全画面展開", "제어판과 알림을 한 화면에 표시하고 더 내리면 전체 확장", "Contrôles et notifications réunis ; tirez davantage pour tout afficher", "Steuerung und Benachrichtigungen zusammen; weiterziehen für Vollbild", "Управление и уведомления вместе; потяните ниже для полного вида"}},
    {{"屏幕左侧下拉进入通知，右侧下拉直达全屏控制中心", "螢幕左側下拉進入通知，右側下拉直達全螢幕控制中心", "Swipe down from left for notifications, right for full Control Center", "画面左から下にスワイプで通知、右から下にスワイプでコントロールセンター", "왼쪽 아래로 스와이프: 알림, 오른쪽 아래로 스와이프: 제어 센터", "Balayez à gauche pour les notifications, à droite pour le centre de contrôle", "Links wischen für Benachrichtigungen, rechts für das Kontrollzentrum", "Свайп слева — уведомления, справа — центр управления"}},
    {{"封面卡片", "封面卡片", "Cover Card", "カバーカード", "커버 카드", "Carte pochette", "Cover-Karte", "Обложка"}},
    {{"宽版封面", "寬版封面", "Wide Cover", "ワイドカバー", "와이드 커버", "Pochette large", "Breites Cover", "Широкая"}},
    {{"透明悬浮", "透明懸浮", "Translucent Pill", "半透明フロート", "반투명 플로팅", "Pilule translucide", "Transparent", "Прозрачная"}},
    {{"毛玻璃·封面", "毛玻璃·封面", "Blur · Cover", "ぼかし・カバー", "블러 · 커버", "Flou · Pochette", "Unschärfe · Cover", "Размытие · Арт"}},
    {{"毛玻璃·纯净", "毛玻璃·純淨", "Blur · Clean", "ぼかし・シンプル", "블러 · 심플", "Flou · Épuré", "Unschärfe · Pur", "Размытие · Чисто"}},
    {{"条", "條", "items", "件", "개", "éléments", "Einträge", "зап."}},
    {{"张", "張", "images", "枚", "장", "images", "Bilder", "изобр."}},
    {{"首", "首", "tracks", "曲", "곡", "titres", "Titel", "треков"}},
    {{"项", "項", "items", "件", "개", "éléments", "Einträge", "элем."}},
    {{"上限", "上限", "Limit", "上限", "최대", "Limite", "Limit", "Лимит"}},
    {{"已缓存", "已快取", "Cached", "キャッシュ済", "캐시됨", "En cache", "Im Cache", "В кэше"}},
    {{"当前暂无缓存", "目前暫無快取", "No cached items", "キャッシュなし", "캐시된 항목 없음", "Aucun cache", "Kein Cache", "Кэш пуст"}},
    {{"%d 项缓存与持久化配置", "%d 項快取與持久化設定", "%d cache & storage items", "%d 件のキャッシュ設定", "%d개 캐시 및 저장소 설정", "%d éléments de cache", "%d Cache-Einträge", "%d настроек кэша"}},
    {{"开启缓存", "開啟快取", "Enable Cache", "キャッシュを有効化", "캐시 사용", "Activer le cache", "Cache aktivieren", "Включить кэш"}},
    {{"开启歌词缓存", "開啟歌詞快取", "Enable Lyrics Cache", "歌詞キャッシュを有効化", "가사 캐시 사용", "Activer le cache paroles", "Liedtext-Cache aktivieren", "Кэшировать тексты"}},
    {{"缓存条目数", "快取條目數", "Max Cached Items", "最大キャッシュ数", "최대 캐시 항목 수", "Nombre max d'entrées", "Max. Cache-Einträge", "Макс. записей"}},
    {{"蓝牙 DAC 歌词缓存", "藍牙 DAC 歌詞快取", "BT DAC Lyrics Cache", "BT DAC 歌詞キャッシュ", "BT DAC 가사 캐시", "Cache paroles BT DAC", "BT-DAC Liedtext-Cache", "Кэш текстов BT ЦАП"}},
    {{"缓存来自蓝牙播放端的歌词，以便重复播放时可以快速匹配并显示全量歌词。", "快取來自藍牙播放端的歌詞，以便重複播放時可以快速配對並顯示全量歌詞。", "Caches lyrics received over Bluetooth so repeated tracks display full synced lyrics instantly.", "Bluetooth 再生時に受信した歌詞を保存し、再再生時に素早く全歌詞を表示します。", "블루투스로 수신한 가사를 캐시해 재재생 시 전체 가사를 빠르게 표시합니다.", "Met en cache les paroles reçues par Bluetooth pour un affichage instantané.", "Speichert per Bluetooth empfangene Liedtexte für schnellen Abruf.", "Кэширует тексты песен по Bluetooth для быстрого показа при повторе."}},
    {{"缓存应用市场中展示的应用与图标包预览图。", "快取應用商店中展示的應用與圖示包預覽圖。", "Caches app icons and icon pack previews shown in the App Store.", "アプリストアのアプリアイコンやプレビュー画像をキャッシュします。", "앱 스토어에 표시되는 앱 및 아이콘 팩 미리보기를 캐시합니다.", "Met en cache les icônes et aperçus de la Boutique.", "Speichert App- und Icon-Pack-Vorschauen im App Store.", "Кэширует иконки и превью в магазине приложений."}},
    {{"图片与曲库缓存", "圖片與曲庫快取", "Image & Library Cache", "画像・ライブラリキャッシュ", "이미지 및 라이브러리 캐시", "Cache images & biblio.", "Bild- & Musik-Cache", "Кэш изображений и медиа"}},

    /* ---- Keys Actions ---- */
    {{"无动作", "無動作", "None", "なし", "동작 없음", "Aucune", "Keine", "Нет"}},
    {{"播放/暂停", "播放/暫停", "Play / Pause", "再生 / 一時停止", "재생 / 일시정지", "Lecture / Pause", "Wiedergabe / Pause", "Воспр. / Пауза"}},
    {{"下一曲", "下一首", "Next Track", "次の曲", "다음 곡", "Piste suivante", "Nächster Titel", "След. трек"}},
    {{"上一曲", "上一首", "Previous Track", "前の曲", "이전 곡", "Piste précédente", "Vorheriger Titel", "Пред. трек"}},
    {{"音量 +", "音量 +", "Volume +", "音量 +", "볼륨 +", "Volume +", "Lautstärke +", "Громкость +"}},
    {{"音量 -", "音量 -", "Volume -", "音量 -", "볼륨 -", "Volume -", "Lautstärke -", "Громкость -"}},
    {{"开关屏幕", "開關螢幕", "Screen Sleep / Wake", "画面オン / オフ", "화면 켜기 / 끄기", "Écran veille / éveil", "Bildschirm ein / aus", "Экран вкл / выкл"}},
    {{"关机", "關機", "Power Off", "電源オフ", "전원 끄기", "Éteindre", "Ausschalten", "Выключение"}},
    {{"快进", "快轉", "Seek Forward", "早送り", "빨리 감기", "Avance rapide", "Vorspulen", "Вперёд"}},
    {{"快退", "倒轉", "Seek Backward", "巻き戻し", "되감기", "Retour rapide", "Zurückspulen", "Назад"}},

    /* ---- Gallery, Video, PyMO, ONS ---- */
    {{"照片墙", "相片牆", "All Photos", "すべての写真", "모든 사진", "Toutes", "Alle Fotos", "Все фото"}},
    {{"正在加载图库…", "正在載入圖庫…", "Loading Photos…", "写真を読み込み中…", "사진 불러오는 중…", "Chargement…", "Fotos werden geladen…", "Загрузка фото…"}},
    {{"正在扫描存储卡中的图片和专辑封面", "正在掃描記憶卡中的圖片和專輯封面", "Scanning images and album artwork on SD card", "SD カード内の画像とカバーをスキャン中", "SD 카드의 이미지 및 앨범 커버 스캔 중", "Analyse des images sur la carte SD", "Durchsuche SD-Karte nach Bildern", "Поиск изображений на карте памяти"}},
    {{"还没有图片\n把 JPG / PNG / BMP 放到存储卡的 Pictures 文件夹", "還沒有圖片\n把 JPG / PNG / BMP 放到記憶卡的 Pictures 資料夾", "No photos yet\nPut JPG / PNG / BMP files in /Pictures on SD card", "写真がありません\nSD カードの Pictures フォルダに画像を入れてください", "사진이 없습니다\nSD 카드의 Pictures 폴더에 JPG/PNG/BMP를 넣으세요", "Aucune photo\nPlacez vos JPG / PNG / BMP dans /Pictures", "Keine Fotos\nJPG / PNG / BMP in /Pictures auf der SD-Karte ablegen", "Нет фото\nПоместите JPG / PNG / BMP в папку /Pictures"}},
    {{"这里还没有图片", "這裡還沒有圖片", "No photos in this folder", "このフォルダに写真はありません", "이 폴더에 사진이 없습니다", "Aucune photo ici", "Keine Fotos hier", "В этой папке нет фото"}},
    {{"图库设置", "圖庫設定", "Photo Settings", "写真設定", "사진 설정", "Paramètres Photos", "Foto-Einstellungen", "Настройки Фото"}},
    {{"扫描", "掃描", "Scanning", "スキャン", "스캔", "Analyse", "Scannen", "Сканирование"}},
    {{"不排除歌曲专辑图片", "不排除歌曲專輯圖片", "Include Album Artwork", "アルバムアートを含める", "앨범 커버 포함", "Inclure les pochettes", "Albumcover einbeziehen", "Показывать обложки"}},
    {{"关闭时，会排除歌曲同名的图片以及同目录的标准专辑封面；开启后，这些图片会显示在图库里。", "關閉時，會排除歌曲同名的圖片以及同目錄的標準專輯封面；開啟後，這些圖片會顯示在圖庫裡。", "When off, track-named and folder album covers are hidden from Photos. Turn on to show them.", "オフにすると曲と同名の画像やアルバムカバーを除外します。オンにすると表示します。", "끄면 곡과 같은 이름의 이미지와 앨범 커버를 제외합니다. 켜면 사진에 표시됩니다.", "Masque les pochettes d'album quand désactivé ; activez pour les afficher.", "Blendet Albumcover aus, wenn deaktiviert; aktivieren zum Anzeigen.", "При отключении скрывает обложки альбомов; включите для показа."}},
    {{"显示", "顯示", "Display", "表示", "표시", "Affichage", "Anzeige", "Отображение"}},
    {{"显示无法解析的照片", "顯示無法解析的照片", "Show Unreadable Photos", "読込不可の画像を表示", "읽을 수 없는 사진 표시", "Afficher photos illisibles", "Unlesbare Fotos zeigen", "Повреждённые фото"}},
    {{"关闭时会隐藏无法解析的照片；打开后仍然显示。", "關閉時會隱藏無法解析的照片；打開後仍然顯示。", "Hides corrupt or unsupported image files when off.", "オフにすると読み込めない画像を非表示にします。", "끄면 읽을 수 없는 사진 파일을 숨깁니다.", "Masque les images illisibles lorsque désactivé.", "Blendet unlesbare Fotos aus, wenn deaktiviert.", "Скрывает неподдерживаемые файлы при отключении."}},
    {{"正在整理视频封面，请稍后，已完成 %d/%d", "正在整理影片封面，請稍後，已完成 %d/%d", "Generating thumbnails… (%d/%d)", "サムネイル生成中… (%d/%d)", "동영상 썸네일 생성 중… (%d/%d)", "Miniatures en cours… (%d/%d)", "Vorschauen werden erstellt… (%d/%d)", "Создание превью… (%d/%d)"}},
    {{"还没有视频\n把 MPEG-1 (.mpg) 文件放到\n存储卡 Videos 文件夹", "還沒有影片\n把 MPEG-1 (.mpg) 檔案放到\n記憶卡 Videos 資料夾", "No videos yet\nPut MPEG-1 (.mpg) files in\n/Videos on SD card", "動画がありません\nMPEG-1 (.mpg) ファイルを\nSD カードの Videos フォルダに入れてください", "동영상이 없습니다\nMPEG-1 (.mpg) 파일을\nSD 카드의 Videos 폴더에 넣으세요", "Aucune vidéo\nPlacez des fichiers .mpg dans\n/Videos sur la carte SD", "Keine Videos\nMPEG-1 (.mpg) Dateien in\n/Videos auf der SD-Karte ablegen", "Нет видео\nПоместите файлы .mpg\nв папку /Videos на карте"}},
    {{"视频设置", "影片設定", "Video Settings", "ビデオ設定", "동영상 설정", "Paramètres Vidéo", "Video-Einstellungen", "Настройки Видео"}},
    {{"预览", "預覽", "Thumbnails", "プレビュー", "미리보기", "Aperçus", "Vorschau", "Превью"}},
    {{"重新生成全部预览", "重新產生全部預覽", "Regenerate All Thumbnails", "サムネイルを再生成", "모든 미리보기 다시 생성", "Régénérer les miniatures", "Vorschauen neu erstellen", "Обновить все превью"}},
    {{"删除旧预览并重新提取", "刪除舊預覽並重新提取", "Clear old previews and re-extract frames", "古いサムネイルを削除して再抽出", "기존 미리보기를 삭제하고 다시 추출", "Supprimer et réextraire les miniatures", "Alte Vorschauen löschen und neu extrahieren", "Удалить старые превью и создать заново"}},
    {{"首次进入视频时会为每个视频生成预览帧，取约 10% 位置的一帧。预览图片保存在隐藏目录中，不会出现在图库里。", "首次進入影片時會為每個影片產生預覽影格，取約 10% 位置的一格。預覽圖片儲存在隱藏目錄中，不會出現在圖庫裡。", "Extracts a preview frame at ~10% of each video on first visit. Thumbnails are stored in a hidden folder and won't appear in Photos.", "初回表示時に各動画の約 10% 位置からプレビューを生成します。隠しフォルダに保存され写真には表示されません。", "처음 열 때 각 동영상의 약 10% 지점에서 썸네일을 생성합니다. 숨김 폴더에 저장되어 사진 앱에 표시되지 않습니다.", "Extrait une image d'aperçu à ~10% de chaque vidéo dans un dossier caché.", "Erstellt beim ersten Öffnen eine Vorschau bei ca. 10% in einem versteckten Ordner.", "Создаёт превью на ~10% длительности видео в скрытой папке."}},
    {{"游戏", "遊戲", "Games", "ゲーム", "게임", "Jeux", "Spiele", "Игры"}},
    {{"正在启动：", "正在啟動：", "Launching:", "起動中：", "실행 중:", "Lancement :", "Starte:", "Запуск:"}},
    {{"正在启动", "正在啟動", "Launching", "起動中", "실행 중", "Lancement", "Starte", "Запуск"}},
    {{"游戏已退出", "遊戲已退出", "Game exited", "ゲームを終了しました", "게임이 종료되었습니다", "Jeu fermé", "Spiel beendet", "Игра завершена"}},
    {{"无法启动 PyMO 模拟器（请确认已安装 shelf-pymo）", "無法啟動 PyMO 模擬器（請確認已安裝 shelf-pymo）", "Cannot launch PyMO (check shelf-pymo installation)", "PyMO を起動できません（shelf-pymo を確認）", "PyMO를 실행할 수 없습니다 (shelf-pymo 확인)", "Impossible de lancer PyMO", "PyMO konnte nicht gestartet werden", "Не удалось запустить PyMO"}},
    {{"无法启动 ONS 模拟器（请确认已安装 shelf-ons）", "無法啟動 ONS 模擬器（請確認已安裝 shelf-ons）", "Cannot launch ONScripter (check shelf-ons installation)", "ONS を起動できません（shelf-ons を確認）", "ONS를 실행할 수 없습니다 (shelf-ons 확인)", "Impossible de lancer ONScripter", "ONS konnte nicht gestartet werden", "Не удалось запустить ONS"}},
    {{"PyMO 视觉小说 · 点击启动", "PyMO 視覺小說 · 點擊啟動", "PyMO Visual Novel · Tap to play", "PyMO ノベルゲーム・タップで起動", "PyMO 비주얼 노벨 · 탭하여 실행", "Visual novel PyMO · Appuyer", "PyMO Visual Novel · Tippen", "PyMO новелла · Нажмите"}},
    {{"ONScripter 视觉小说 · 点击启动", "ONScripter 視覺小說 · 點擊啟動", "ONScripter Visual Novel · Tap to play", "ONScripter ノベルゲーム・タップで起動", "ONScripter 비주얼 노벨 · 탭하여 실행", "Visual novel ONS · Appuyer", "ONS Visual Novel · Tippen", "ONS новелла · Нажмите"}},
    {{"正在扫描游戏…", "正在掃描遊戲…", "Scanning games…", "ゲームをスキャン中…", "게임 스캔 중…", "Recherche de jeux…", "Suche Spiele…", "Поиск игр…"}},
    {{"还没有 PyMO 游戏\n把 .pymo 游戏文件夹放到存储卡\nGames 文件夹，再在设置里重新扫描", "還沒有 PyMO 遊戲\n把 .pymo 遊戲資料夾放到記憶卡\nGames 資料夾，再在設定裡重新掃描", "No PyMO games found\nPlace game folders in /Games on SD card\nthen rescan in Settings", "PyMO ゲームがありません\nSD カードの Games フォルダに配置し\n設定から再スキャンしてください", "PyMO 게임이 없습니다\nSD 카드의 Games 폴더에 넣고\n설정에서 다시 스캔하세요", "Aucun jeu PyMO\nPlacez les dossiers dans /Games\npuis relancez le scan", "Keine PyMO-Spiele\nOrdner in /Games ablegen und\nin Einstellungen neu scannen", "Нет игр PyMO\nПоместите игры в /Games\nи обновите в настройках"}},
    {{"还没有 ONS 游戏\n把包含 nscript.dat 的游戏文件夹放到存储卡\nGames 文件夹，再在设置里重新扫描", "還沒有 ONS 遊戲\n把包含 nscript.dat 的遊戲資料夾放到記憶卡\nGames 資料夾，再在設定裡重新掃描", "No ONS games found\nPlace folders containing nscript.dat in /Games\nthen rescan in Settings", "ONS ゲームがありません\nnscript.dat を含むフォルダを Games へ配置し\n設定から再スキャンしてください", "ONS 게임이 없습니다\nnscript.dat 폴더를 Games에 넣고\n설정에서 다시 스캔하세요", "Aucun jeu ONS\nPlacez les dossiers avec nscript.dat dans /Games\npuis relancez le scan", "Keine ONS-Spiele\nOrdner mit nscript.dat in /Games ablegen\nund neu scannen", "Нет игр ONS\nПоместите папки с nscript.dat в /Games\nи обновите в настройках"}},
    {{"PyMO 设置", "PyMO 設定", "PyMO Settings", "PyMO 設定", "PyMO 설정", "Paramètres PyMO", "PyMO-Einstellungen", "Настройки PyMO"}},
    {{"ONS 设置", "ONS 設定", "ONS Settings", "ONS 設定", "ONS 설정", "Paramètres ONS", "ONS-Einstellungen", "Настройки ONS"}},
    {{"重新扫描游戏", "重新掃描遊戲", "Rescan Games", "ゲームを再スキャン", "게임 다시 스캔", "Rescanner les jeux", "Spiele neu scannen", "Пересканировать игры"}},
    {{"清除上次游戏", "清除上次遊戲", "Clear Last Game", "前回のゲームをクリア", "최근 게임 기록 지우기", "Effacer le dernier jeu", "Letztes Spiel löschen", "Сбросить последнюю игру"}},
    {{"重新扫描会按 Games 目录刷新游戏列表。\n清除上次游戏后，游戏页右侧的快速恢复按钮会隐藏。", "重新掃描會按 Games 目錄重新整理遊戲列表。\n清除上次遊戲後，遊戲頁右側的快速恢復按鈕會隱藏。", "Rescan refreshes the list from /Games.\nClearing last game hides the quick-resume button.", "再スキャンで Games フォルダから一覧を更新します。\n履歴を消去すると再開ボタンが非表示になります。", "다시 스캔하면 Games 폴더 목록을 새로고침합니다.\n기록을 지우면 빠른 재개 버튼이 숨겨집니다.", "Actualise la liste depuis /Games.\nEffacer le dernier jeu masque le bouton de reprise.", "Aktualisiert die Liste aus /Games.\nLöschen blendet die Schnellfortsetzen-Taste aus.", "Обновляет список из /Games.\nСброс скроет кнопку быстрого продолжения."}},

    /* ---- Clock, Files, Notes, Mini-App Chrome ---- */
    {{"闹钟", "鬧鐘", "Alarm", "アラーム", "알람", "Alarme", "Wecker", "Будильник"}},
    {{"秒表", "碼錶", "Stopwatch", "ストップウォッチ", "스톱워치", "Chrono", "Stoppuhr", "Секундомер"}},
    {{"添加闹钟", "新增鬧鐘", "Add Alarm", "アラーム追加", "알람 추가", "Ajouter alarme", "Wecker hinzufügen", "Добавить"}},
    {{"添加", "新增", "Add", "追加", "추가", "Ajouter", "Hinzufügen", "Добавить"}},
    {{"还没有闹钟\n点右上角添加", "還沒有鬧鐘\n點右上角新增", "No alarms yet\nTap top-right to add", "アラームがありません\n右上から追加してください", "알람이 없습니다\n오른쪽 위에서 추가하세요", "Aucune alarme\nAppuyez en haut à droite", "Keine Wecker\nOben rechts hinzufügen", "Нет будильников\nНажмите сверху справа"}},
    {{"已开", "已開", "On", "オン", "켜짐", "On", "Ein", "Вкл"}},
    {{"开始", "開始", "Start", "開始", "시작", "Démarrer", "Start", "Старт"}},
    {{"暂停", "暫停", "Pause", "一時停止", "일시정지", "Pause", "Pause", "Пауза"}},
    {{"计次", "計次", "Lap", "ラップ", "랩", "Tour", "Runde", "Круг"}},
    {{"清零", "歸零", "Reset", "リセット", "초기화", "Réinit.", "Reset", "Сброс"}},
    {{"RTC 时间不可用，请等待系统校时", "RTC 時間不可用，請等待系統校時", "RTC unavailable, waiting for time sync", "RTC 時刻が無効です。同期待ち", "RTC 시간 없음, 동기화 대기 중", "RTC indisponible, attente synchro", "RTC nicht verfügbar", "RTC недоступен, ожидание синхр."}},
    {{"存储卡", "記憶卡", "SD Card", "SD カード", "SD 카드", "Carte SD", "SD-Karte", "Карта SD"}},
    {{"正在播放：", "正在播放：", "Playing:", "再生中：", "재생 중:", "Lecture :", "Wiedergabe:", "Играет:"}},
    {{"视频播放结束", "影片播放結束", "Video finished", "動画再生終了", "동영상 재생 완료", "Vidéo terminée", "Video beendet", "Видео завершено"}},
    {{"无法启动视频播放器", "無法啟動影片播放器", "Cannot launch video player", "動画プレーヤーを起動できません", "동영상 플레이어 실행 불가", "Impossible de lancer la vidéo", "Videoplayer konnte nicht starten", "Ошибка запуска видео"}},
    {{"此文件类型暂不支持打开", "此檔案類型暫不支援開啟", "Unsupported file type", "このファイル形式は非対応です", "지원하지 않는 파일 형식", "Type de fichier non pris en charge", "Dateityp nicht unterstützt", "Формат не поддерживается"}},
    {{"已删除", "已刪除", "Deleted", "削除しました", "삭제됨", "Supprimé", "Gelöscht", "Удалено"}},
    {{"已删除文件夹", "已刪除資料夾", "Folder deleted", "フォルダを削除しました", "폴더 삭제됨", "Dossier supprimé", "Ordner gelöscht", "Папка удалена"}},
    {{"无法删除（文件夹可能不为空）", "無法刪除（資料夾可能不為空）", "Cannot delete (folder may not be empty)", "削除できません（空でない可能性があります）", "삭제 불가 (폴더가 비어 있지 않음)", "Suppression impossible (dossier non vide)", "Löschen fehlgeschlagen", "Не удалось удалить (папка не пуста)"}},
    {{"名称无效", "名稱無效", "Invalid name", "無効な名前", "잘못된 이름", "Nom invalide", "Ungültiger Name", "Неверное имя"}},
    {{"已新建文件夹", "已新增資料夾", "Folder created", "フォルダを作成しました", "폴더 생성됨", "Dossier créé", "Ordner erstellt", "Папка создана"}},
    {{"新建失败", "新增失敗", "Creation failed", "作成に失敗しました", "생성 실패", "Échec de création", "Erstellen fehlgeschlagen", "Ошибка создания"}},
    {{"已重命名", "已重新命名", "Renamed", "名前を変更しました", "이름 변경됨", "Renommé", "Umbenannt", "Переименовано"}},
    {{"重命名失败", "重新命名失敗", "Rename failed", "名前変更に失敗", "이름 변경 실패", "Échec du renommage", "Umbenennen fehlgeschlagen", "Ошибка переименования"}},
    {{"确认删除？", "確認刪除？", "Confirm Delete?", "削除しますか？", "삭제하시겠습니까?", "Confirmer la suppression ?", "Wirklich löschen?", "Удалить?"}},
    {{"重命名", "重新命名", "Rename", "名前変更", "이름 바꾸기", "Renommer", "Umbenennen", "Переименовать"}},
    {{"新建文件夹", "新增資料夾", "New Folder", "新規フォルダ", "새 폴더", "Nouveau dossier", "Neuer Ordner", "Новая папка"}},
    {{"无法读取目录", "無法讀取目錄", "Cannot read directory", "フォルダを読み込めません", "디렉토리를 읽을 수 없음", "Impossible de lire le dossier", "Ordner nicht lesbar", "Не удалось открыть папку"}},
    {{"文件夹", "資料夾", "Folder", "フォルダ", "폴더", "Dossier", "Ordner", "Папка"}},
    {{"空文件夹", "空資料夾", "Empty folder", "空のフォルダ", "빈 폴더", "Dossier vide", "Leerer Ordner", "Пустая папка"}},
    {{"点击音频/视频可直接播放", "點擊音訊/影片可直接播放", "Tap audio or video files to play", "音声・動画ファイルをタップして再生", "오디오/동영상을 탭하여 바로 재생", "Appuyez sur un média pour lire", "Audio/Video zum Abspielen tippen", "Нажмите на аудио/видео для запуска"}},
    {{"记事本", "記事本", "Notes", "メモ", "메모", "Notes", "Notizen", "Заметки"}},
    {{"搜索笔记", "搜尋筆記", "Search notes", "メモを検索", "메모 검색", "Rechercher…", "Notizen suchen", "Поиск заметок"}},
    {{"新建", "新增", "New", "新規", "새 메모", "Nouveau", "Neu", "Создать"}},
    {{"编辑笔记", "編輯筆記", "Edit Note", "メモを編集", "메모 편집", "Modifier", "Bearbeiten", "Редактировать"}},
    {{"新建笔记", "新增筆記", "New Note", "新規メモ", "새 메모", "Nouvelle note", "Neue Notiz", "Новая заметка"}},
    {{"标题", "標題", "Title", "タイトル", "제목", "Titre", "Titel", "Заголовок"}},
    {{"写点什么…", "寫點什麼…", "Write something…", "入力してください…", "내용을 입력하세요…", "Écrivez quelque chose…", "Etwas schreiben…", "Напишите что-нибудь…"}},
    {{"字", "字", "chars", "文字", "자", "car.", "Zeichen", "симв."}},
    {{"未保存", "未儲存", "Unsaved", "未保存", "저장 안 됨", "Non enregistré", "Ungespeichert", "Не сохранено"}},
    {{"保存失败", "儲存失敗", "Save failed", "保存失敗", "저장 실패", "Échec", "Fehler", "Ошибка"}},
    {{"新笔记", "新筆記", "New note", "新規", "새 메모", "Nouveau", "Neu", "Новая"}},
    {{"未命名笔记", "未命名筆記", "Untitled Note", "無題のメモ", "제목 없는 메모", "Note sans titre", "Ohne Titel", "Без названия"}},
    {{"（空白笔记）", "（空白筆記）", "(Empty note)", "（空のメモ）", "(빈 메모)", "(Note vide)", "(Leere Notiz)", "(Пустая заметка)"}},
    {{"删除这篇笔记？", "刪除這篇筆記？", "Delete this note?", "このメモを削除しますか？", "이 메모를 삭제할까요?", "Supprimer cette note ?", "Notiz löschen?", "Удалить заметку?"}},
    {{"删除后无法恢复", "刪除後無法恢復", "This cannot be undone", "削除すると元に戻せません", "삭제 후 복구할 수 없습니다", "Cette action est irréversible", "Kann nicht rückgängig gemacht werden", "Восстановление невозможно"}},
    {{"没有找到匹配的笔记", "沒有找到符合的筆記", "No matching notes", "一致するメモがありません", "일치하는 메모 없음", "Aucune note trouvée", "Keine Notizen gefunden", "Заметки не найдены"}},
    {{"还没有笔记\n点右上角“新建”开始记录", "還沒有筆記\n點右上角「新增」開始記錄", "No notes yet\nTap New at top-right to start", "メモがありません\n右上の「新規」から作成できます", "메모가 없습니다\n오른쪽 위 '새 메모'를 눌러 시작하세요", "Aucune note\nAppuyez sur Nouveau en haut à droite", "Keine Notizen\nOben rechts auf Neu tippen", "Нет заметок\nНажмите «Создать» сверху справа"}},
    {{"无法加载 Mini-App", "無法載入 Mini-App", "Cannot load Mini-App", "Mini-App を読み込めません", "Mini-App을 불러올 수 없습니다", "Impossible de charger la Mini-App", "Mini-App konnte nicht geladen werden", "Не удалось загрузить Mini-App"}},
    {{"无法启动外部应用", "無法啟動外部應用", "Cannot launch external app", "外部アプリを起動できません", "외부 앱을 실행할 수 없습니다", "Impossible de lancer l'application", "Externe App konnte nicht starten", "Не удалось запустить приложение"}},

    /* ---- App Store & Widgets & Music UI Extras ---- */
    {{"正在从 GitHub 获取商店目录…", "正在從 GitHub 取得商店目錄…", "Fetching catalog from GitHub…", "GitHub からカタログを取得中…", "GitHub에서 스토어 목록 가져오는 중…", "Récupération du catalogue…", "Katalog wird geladen…", "Загрузка каталога с GitHub…"}},
    {{"尚未加载商店目录，点击下方按钮获取", "尚未載入商店目錄，點擊下方按鈕取得", "Catalog not loaded yet. Tap below to fetch.", "カタログ未読み込み。下のボタンで取得", "목록이 아직 로드되지 않았습니다", "Catalogue non chargé. Appuyez ci-dessous.", "Katalog nicht geladen. Unten aktualisieren.", "Каталог не загружен. Нажмите ниже."}},
    {{"刷新目录", "重新整理目錄", "Refresh Catalog", "カタログを更新", "목록 새로고침", "Actualiser", "Aktualisieren", "Обновить"}},
    {{"正在安装…", "正在安裝…", "Installing…", "インストール中…", "설치 중…", "Installation…", "Installiere…", "Установка…"}},
    {{"原生 ELF", "原生 ELF", "Native ELF", "ネイティブ", "네이티브 ELF", "Natif ELF", "Nativ ELF", "Нативный"}},
    {{"暂无已安装的商店应用", "暫無已安裝的商店應用", "No installed store apps", "インストール済みアプリなし", "설치된 스토어 앱 없음", "Aucune app installée", "Keine installierten Apps", "Нет установленных приложений"}},
    {{"该分类下暂无应用", "該分類下暫無應用", "No apps in this category", "このカテゴリにアプリはありません", "이 카테고리에 앱이 없습니다", "Aucune app ici", "Keine Apps in dieser Kategorie", "В категории нет приложений"}},
    {{"发现 %d 项可用更新", "發現 %d 項可用更新", "%d updates available", "%d 件の更新があります", "%d개의 업데이트 사용 가능", "%d mises à jour", "%d Updates verfügbar", "Доступно обновлений: %d"}},
    {{"点击右侧按钮可一键更新", "點擊右側按鈕可一鍵更新", "Tap the button on the right to update all", "右のボタンで一括更新できます", "오른쪽 버튼으로 한 번에 업데이트", "Appuyez à droite pour tout mettre à jour", "Rechts tippen zum Aktualisieren", "Нажмите справа для обновления"}},
    {{"已检查商店应用与图标主题包", "已檢查商店應用與圖示主題包", "Checked store apps and icon packs", "アプリとアイコンパックを確認済み", "앱 및 아이콘 팩 확인 완료", "Apps et packs d'icônes vérifiés", "Apps und Icon-Packs geprüft", "Приложения и иконки проверены"}},
    {{"透明时间", "透明時間", "Transparent Clock", "透過時計", "투명 시계", "Horloge transparente", "Transparente Uhr", "Прозрачные часы"}},
    {{"精致时钟", "精緻時鐘", "Compact Clock", "コンパクト時計", "컴팩트 시계", "Horloge compacte", "Kompakte Uhr", "Компактные часы"}},
    {{"大号时钟", "大號時鐘", "Large Clock", "大きな時計", "대형 시계", "Grande horloge", "Große Uhr", "Большие часы"}},
    {{"音乐卡片 · 封面", "音樂卡片 · 封面", "Music Card · Cover", "音楽カード・カバー", "음악 카드 · 커버", "Musique · Pochette", "Musik · Cover", "Музыка · Обложка"}},
    {{"音乐卡片 · 半透明", "音樂卡片 · 半透明", "Music Card · Glass", "音楽カード・半透明", "음악 카드 · 반투명", "Musique · Verre", "Musik · Glas", "Музыка · Стекло"}},
    {{"实时歌词卡片", "即時歌詞卡片", "Live Lyrics Card", "リアルタイム歌詞", "실시간 가사 카드", "Paroles en direct", "Live-Liedtext", "Живые тексты"}},
    {{"音乐胶囊 · 透明悬浮", "音樂膠囊 · 透明懸浮", "Music Pill · Glass", "音楽ピル・透過", "음악 필 · 투명", "Pilule musique", "Musik-Pille", "Капсула музыки"}},
    {{"音乐条 · 封面背景", "音樂條 · 封面背景", "Music Bar · Cover", "音楽バー・カバー", "음악 바 · 커버", "Barre musique", "Musikleiste", "Панель музыки"}},
    {{"桌面透明大字时间与日期", "桌面透明大字時間與日期", "Transparent large clock and date", "透過表示の大きな時刻と日付", "투명 대형 시계와 날짜", "Heure et date transparentes", "Transparente große Uhr", "Прозрачные часы и дата"}},
    {{"紧凑不透明浅色时钟卡片", "緊湊不透明淺色時鐘卡片", "Compact solid clock card", "コンパクトな時計カード", "컴팩트한 시계 카드", "Carte horloge compacte", "Kompakte Uhrenkarte", "Компактная карточка часов"}},
    {{"醒目大号时间表达卡片", "醒目大號時間表達卡片", "Bold oversized expressive clock", "見やすい大型時計カード", "눈에 띄는 대형 시계 카드", "Grande carte horloge", "Große ausdrucksstarke Uhr", "Крупные часы"}},
    {{"极光叠层专辑封面与艺人名称", "極光疊層專輯封面與藝人名稱", "Aurora stacked covers with artist name", "オーロラ背景の重ねカバーとアーティスト名", "오로라 겹침 커버와 아티스트 이름", "Pochettes superposées et artiste", "Aurora-Stapelcover mit Künstler", "Стек обложек и артист"}},
    {{"随机展示一张图库照片", "隨機展示一張圖庫照片", "Shows a random photo from Photos", "写真からランダムに 1 枚表示", "사진에서 무작위 사진 표시", "Affiche une photo aléatoire", "Zeigt ein zufälliges Foto", "Случайное фото из галереи"}},
    {{"极光背景与多专辑叠层封面", "極光背景與多專輯疊層封面", "Aurora backdrop with stacked album covers", "オーロラ背景と複数アルバムカバー", "오로라 배경과 다중 앨범 커버", "Fond aurore et pochettes empilées", "Aurora-Hintergrund mit Cover-Stapel", "Фон-сияние и стек обложек"}},
    {{"专辑封面背景，直接控播切歌", "專輯封面背景，直接控播切歌", "Album art card with playback controls", "カバー背景で直接再生操作", "앨범 커버 배경과 재생 제어", "Pochette avec contrôles de lecture", "Cover-Karte mit Steuerung", "Обложка с управлением"}},
    {{"锁屏同款半透明毛玻璃音乐卡片", "鎖屏同款半透明毛玻璃音樂卡片", "Frosted glass music card matching lockscreen", "ロック画面風の半透明音楽カード", "잠금화면 스타일 반투명 음악 카드", "Carte verre dépoli style écran verrouillé", "Milchglas-Musikkarte", "Стеклянная карточка музыки"}},
    {{"专辑封面铺底，点击直达专辑", "專輯封面鋪底，點擊直達專輯", "Album artwork background; tap to open", "カバー背景、タップでアルバムへ", "앨범 커버 배경, 탭하여 열기", "Pochette plein cadre, appuyez pour ouvrir", "Albumcover-Hintergrund, tippen zum Öffnen", "Обложка альбома, нажмите для открытия"}},
    {{"专辑封面铺底，点击即播随机单曲", "專輯封面鋪底，點擊即播隨機單曲", "Artwork background; tap to play random track", "カバー背景、タップでランダム再生", "커버 배경, 탭하여 랜덤 곡 재생", "Pochette plein cadre, lecture aléatoire", "Cover-Hintergrund, tippen für Zufallstitel", "Нажмите для случайного трека"}},
    {{"极光半透明桌面实时同步歌词", "極光半透明桌面即時同步歌詞", "Translucent aurora live synced lyrics", "オーロラ半透明のリアルタイム歌詞", "오로라 반투명 실시간 동기화 가사", "Paroles synchronisées sur fond aurore", "Live-Liedtext auf Aurora-Hintergrund", "Синхронные тексты на рабочем столе"}},
    {{"锁屏同款轻盈透明悬浮控制条", "鎖屏同款輕盈透明懸浮控制條", "Lightweight translucent floating control pill", "軽やかな透過フローティング操作バー", "가벼운 반투명 플로팅 제어 바", "Barre flottante légère et translucide", "Leichte transparente Steuerleiste", "Лёгкая прозрачная панель"}},
    {{"紧凑 4×1 专辑封面背景音乐条", "緊湊 4×1 專輯封面背景音樂條", "Compact 4×1 album art music bar", "コンパクト 4×1 カバー背景バー", "컴팩트 4×1 앨범 커버 음악 바", "Barre musicale 4×1 avec pochette", "Kompakte 4×1 Cover-Musikleiste", "Компактная панель 4×1"}},
    {{"播放操作", "播放操作", "Playback Actions", "再生操作", "재생 작업", "Actions de lecture", "Wiedergabeaktionen", "Действия"}},
    {{"共 %d 首曲目", "共 %d 首曲目", "%d tracks", "全 %d 曲", "총 %d곡", "%d titres", "%d Titel", "%d треков"}},
    {{"替换队列并播放", "替換佇列並播放", "Replace Queue & Play", "キューを置換して再生", "대기열 교체 및 재생", "Remplacer la file et lire", "Warteschlange ersetzen", "Заменить очередь"}},
    {{"接下来播放", "接下來播放", "Play Next", "次に再生", "다음에 재생", "Lire ensuite", "Als Nächstes", "Играть следующим"}},
    {{"添加到播放队列末尾", "新增到播放佇列結尾", "Add to End of Queue", "キューの末尾に追加", "재생 대기열 끝에 추가", "Ajouter à la fin", "An Warteschlange anfügen", "В конец очереди"}},
    {{"查看所属专辑", "查看所屬專輯", "View Album", "アルバムを表示", "앨범 보기", "Voir l'album", "Album anzeigen", "Открыть альбом"}},
    {{"查看艺人", "查看藝人", "View Artist", "アーティストを表示", "아티스트 보기", "Voir l'artiste", "Künstler anzeigen", "Открыть артиста"}},
    {{"搜索艺人", "搜尋藝人", "Search artists", "アーティストを検索", "아티스트 검색", "Chercher un artiste", "Künstler suchen", "Поиск артистов"}},
    {{"搜索专辑或艺人", "搜尋專輯或藝人", "Search albums or artists", "アルバム・アーティスト検索", "앨범 또는 아티스트 검색", "Chercher albums / artistes", "Alben / Künstler suchen", "Поиск альбомов и артистов"}},
    {{"搜索专辑、艺人或年份", "搜尋專輯、藝人或年份", "Search albums, artists, or year", "アルバム・アーティスト・年を検索", "앨범, 아티스트 또는 연도 검색", "Chercher albums, artistes, année", "Alben, Künstler, Jahr suchen", "Поиск альбомов, артистов, года"}},
    {{"搜索歌曲、艺人或专辑", "搜尋歌曲、藝人或專輯", "Search songs, artists, or albums", "曲・アーティスト・アルバムを検索", "곡, 아티스트 또는 앨범 검색", "Chercher titres, artistes, albums", "Titel, Künstler, Alben suchen", "Поиск треков, артистов, альбомов"}},
    {{"搜索专辑", "搜尋專輯", "Search albums", "アルバムを検索", "앨범 검색", "Chercher un album", "Alben suchen", "Поиск альбомов"}},
    {{"搜索文件夹", "搜尋資料夾", "Search folders", "フォルダを検索", "폴더 검색", "Chercher un dossier", "Ordner suchen", "Поиск папок"}},
    {{"这里将展示你播放最多的艺人。", "這裡將展示你播放最多的藝人。", "Your most played artists will appear here.", "よく聴くアーティストがここに表示されます。", "가장 많이 들은 아티스트가 여기에 표시됩니다.", "Vos artistes les plus écoutés apparaîtront ici.", "Deine meistgehörten Künstler erscheinen hier.", "Здесь появятся ваши любимые артисты."}},
    {{"这里将展示你播放最多的专辑。", "這裡將展示你播放最多的專輯。", "Your most played albums will appear here.", "よく聴くアルバムがここに表示されます。", "가장 많이 들은 앨범이 여기에 표시됩니다.", "Vos albums les plus écoutés apparaîtront ici.", "Deine meistgehörten Alben erscheinen hier.", "Здесь появятся ваши любимые альбомы."}},
    {{"暂无歌词", "暫無歌詞", "No lyrics", "歌詞がありません", "가사 없음", "Aucune parole", "Kein Liedtext", "Нет текста"}},
    {{"正在缓冲音频与歌词…", "正在緩衝音訊與歌詞…", "Buffering audio & lyrics…", "音声と歌詞をバッファ中…", "오디오 및 가사 버퍼링 중…", "Mise en mémoire tampon…", "Puffere Audio & Liedtext…", "Буферизация аудио и текста…"}},
    {{"暂无在线歌词", "暫無線上歌詞", "No online lyrics", "オンライン歌詞なし", "온라인 가사 없음", "Aucune parole en ligne", "Kein Online-Liedtext", "Нет онлайн-текста"}},
    {{"蓝牙 DAC 播放中\n在手机端开启蓝牙歌词可实时显示", "藍牙 DAC 播放中\n在手機端開啟藍牙歌詞可即時顯示", "Bluetooth DAC Playing\nEnable Bluetooth lyrics on your phone", "Bluetooth DAC 再生中\nスマホ側で Bluetooth 歌詞を有効化", "블루투스 DAC 재생 중\n휴대폰에서 블루투스 가사를 켜세요", "DAC Bluetooth en cours\nActivez les paroles Bluetooth sur le téléphone", "Bluetooth-DAC aktiv\nBluetooth-Liedtexte am Handy aktivieren", "Воспроизведение Bluetooth ЦАП\nВключите тексты по BT на телефоне"}},
    {{"DLNA 正在缓冲音频…\n即将开始播放", "DLNA 正在緩衝音訊…\n即將開始播放", "DLNA buffering audio…\nPlayback starting soon", "DLNA バッファ中…\nまもなく再生開始", "DLNA 오디오 버퍼링 중…\n곧 재생됩니다", "DLNA en tampon…\nLecture imminente", "DLNA puffert Audio…\nWiedergabe startet gleich", "DLNA буферизация…\nСкоро начнётся"}},
    {{"DLNA 无线投送播放中", "DLNA 無線投送播放中", "Playing via DLNA", "DLNA で再生中", "DLNA 무선 재생 중", "Lecture DLNA en cours", "Wiedergabe über DLNA", "Воспроизведение DLNA"}},
    {{"AirPlay 隔空投送播放中", "AirPlay 隔空投送播放中", "Playing via AirPlay", "AirPlay で再生中", "AirPlay 재생 중", "Lecture AirPlay en cours", "Wiedergabe über AirPlay", "Воспроизведение AirPlay"}},
    {{"暂无歌词\n把同名 .lrc 放到歌曲目录", "暫無歌詞\n把同名 .lrc 放到歌曲目錄", "No lyrics\nPlace a matching .lrc file beside the track", "歌詞がありません\n同名の .lrc を曲フォルダへ配置", "가사 없음\n같은 이름의 .lrc 파일을 곡 폴더에 넣으세요", "Aucune parole\nPlacez un fichier .lrc à côté du titre", "Kein Liedtext\nPassende .lrc-Datei neben dem Titel ablegen", "Нет текста\nПоместите .lrc рядом с треком"}},
    {{"暂无播放歌曲", "暫無播放歌曲", "Nothing playing", "再生中の曲はありません", "재생 중인 곡 없음", "Aucune lecture", "Keine Wiedergabe", "Ничего не играет"}},
    {{"清空播放队列？", "清空播放佇列？", "Clear playback queue?", "再生キューをクリア？", "재생 대기열을 비울까요?", "Vider la file de lecture ?", "Warteschlange leeren?", "Очистить очередь?"}},
    {{"将停止当前播放并清空队列中的曲目", "將停止目前播放並清空佇列中的曲目", "Stops playback and removes all tracks from the queue", "再生を停止してキュー内の曲をすべて削除します", "재생을 중지하고 대기열의 모든 곡을 비웁니다", "Arrête la lecture et vide toute la file", "Stoppt die Wiedergabe und leert die Liste", "Остановит воспроизведение и очистит список"}},
    {{"清空队列", "清空佇列", "Clear Queue", "クリア", "비우기", "Vider", "Leeren", "Очистить"}},

    /* ---- Store Options / Uninstall / Local Package Installer (.spkg / .sipk) ---- */
    {{"原生应用", "原生應用", "Native App", "ネイティブ", "네이티브 앱", "App native", "Native App", "Нативное"}},
    {{"第三方应用", "第三方應用", "3rd-Party App", "サードパーティ", "서드파티 앱", "App tierce", "Drittanbieter", "Стороннее"}},
    {{"R1 Shelf 扩展应用", "R1 Shelf 擴充應用", "R1 Shelf Extension App", "R1 Shelf 拡張アプリ", "R1 Shelf 확장 앱", "Extension R1 Shelf", "R1 Shelf Erweiterung", "Расширение R1 Shelf"}},
    {{"第三方桌面图标主题包", "第三方桌面圖示主題包", "Third-party icon theme pack", "サードパーティ製アイコンテーマ", "서드파티 아이콘 테마 팩", "Pack d'icônes tiers", "Drittanbieter-Icon-Pack", "Сторонний пакет иконок"}},
    {{"开启后，每次进入应用市场时自动联网检查应用与图标包更新。", "開啟後，每次進入應用商店時自動聯網檢查應用與圖示包更新。", "Automatically checks for app and icon pack updates when opening App Store.", "アプリストアを開くたびにアプリとアイコンの更新を自動確認します。", "앱 스토어를 열 때마다 앱 및 아이콘 팩 업데이트를 자동으로 확인합니다.", "Vérifie automatiquement les mises à jour à l'ouverture de la Boutique.", "Prüft beim Öffnen des App Stores automatisch auf Updates.", "Автоматически проверяет обновления при открытии магазина."}},
    {{"暂无可卸载的扩展应用或图标包", "暫無可解除安裝的擴充應用或圖示包", "No removable apps or icon packs", "削除可能なアプリやアイコンはありません", "제거 가능한 앱 또는 아이콘 팩 없음", "Aucune app ou pack supprimable", "Keine entfernbaren Apps oder Packs", "Нет удаляемых приложений или тем"}},
    {{"卸载「%s」？", "解除安裝「%s」？", "Uninstall \"%s\"?", "「%s」をアンインストール？", "\"%s\" 제거할까요?", "Désinstaller « %s » ?", "\"%s\" deinstallieren?", "Удалить «%s»?"}},
    {{"将删除该图标包文件；若当前正在使用，将自动切换回系统默认图标包。", "將刪除該圖示包檔案；若目前正在使用，將自動切換回系統預設圖示包。", "Deletes this icon pack. If active, icons will revert to the system default.", "このアイコンパックを削除します。使用中の場合は既定に戻ります。", "이 아이콘 팩을 삭제합니다. 사용 중인 경우 기본 아이콘으로 복원됩니다.", "Supprime ce pack d'icônes et revient au pack par défaut s'il est actif.", "Löscht dieses Icon-Pack und wechselt ggf. zum Standard zurück.", "Удалит пакет иконок и вернёт стандартный, если он активен."}},
    {{"将删除该应用并从桌面移除图标，已保存的本地存档与账号数据不会丢失。", "將刪除該應用並從桌面移除圖示，已儲存的本機存檔與帳號資料不會遺失。", "Removes the app and its icon. Saved local data and accounts are kept.", "アプリとアイコンを削除します。保存済みのデータやアカウントは残ります。", "앱과 아이콘을 제거합니다. 저장된 로컬 데이터는 유지됩니다.", "Supprime l'application et son icône tout en conservant vos données.", "Entfernt die App und das Icon; gespeicherte Daten bleiben erhalten.", "Удалит приложение и иконку; сохранённые данные останутся."}},
    {{"图标包已卸载", "圖示包已解除安裝", "Icon pack uninstalled", "アイコンパックを削除しました", "아이콘 팩이 제거되었습니다", "Pack d'icônes désinstallé", "Icon-Pack deinstalliert", "Пакет иконок удалён"}},
    {{"应用已卸载", "應用已解除安裝", "App uninstalled", "アプリを削除しました", "앱이 제거되었습니다", "Application désinstallée", "App deinstalliert", "Приложение удалено"}},
    {{"已应用图标主题「%s」", "已套用圖示主題「%s」", "Applied icon pack \"%s\"", "「%s」を適用しました", "\"%s\" 아이콘 테마 적용됨", "Pack « %s » appliqué", "Icon-Pack \"%s\" aktiviert", "Применена тема «%s»"}},
    {{"图标包「%s」已安装", "圖示包「%s」已安裝", "Icon pack \"%s\" installed", "「%s」をインストールしました", "\"%s\" 아이콘 팩 설치됨", "Pack « %s » installé", "Icon-Pack \"%s\" installiert", "Пакет «%s» установлен"}},
    {{"图标包「%s」已安装，可点击立即应用", "圖示包「%s」已安裝，可點擊立即套用", "Icon pack \"%s\" installed — tap to apply", "「%s」をインストールしました", "\"%s\" 설치 완료 — 탭하여 적용", "Pack « %s » installé", "Icon-Pack \"%s\" installiert", "Пакет «%s» установлен"}},
    {{"下载图标包「%s」失败", "下載圖示包「%s」失敗", "Failed to download \"%s\"", "「%s」のダウンロードに失敗", "\"%s\" 다운로드 실패", "Échec du téléchargement de « %s »", "Download von \"%s\" fehlgeschlagen", "Ошибка загрузки «%s»"}},
    {{"已安装 %s，桌面图标已更新", "已安裝 %s，桌面圖示已更新", "Installed %s, home screen updated", "%s をインストールしました", "%s 설치 완료", "%s installé", "%s installiert", "%s установлено"}},
    {{"安装 %s 失败，请检查网络或代理", "安裝 %s 失敗，請檢查網路或代理", "Failed to install %s — check network", "%s のインストールに失敗しました", "%s 설치 실패", "Échec de l'installation de %s", "Installation von %s fehlgeschlagen", "Ошибка установки %s"}},
    {{"所有项目均已是最新版本", "所有項目均已是最新版本", "Everything is up to date", "すべて最新です", "모든 항목이 최신 상태입니다", "Tout est à jour", "Alles ist aktuell", "Всё актуально"}},
    {{"全部更新已完成", "全部更新已完成", "All updates completed", "すべての更新が完了しました", "모든 업데이트 완료", "Toutes les mises à jour terminées", "Alle Updates abgeschlossen", "Все обновления завершены"}},
    {{"准备下载…", "準備下載…", "Preparing download…", "ダウンロード準備中…", "다운로드 준비 중…", "Préparation…", "Wird vorbereitet…", "Подготовка…"}},
    {{"准备下载图标包…", "準備下載圖示包…", "Preparing icon pack…", "アイコンパック準備中…", "아이콘 팩 준비 중…", "Préparation du pack…", "Icon-Pack vorbereiten…", "Подготовка темы…"}},
    {{"Shelf 应用包 (.spkg)", "Shelf 應用包 (.spkg)", "Shelf App Package (.spkg)", "Shelf アプリパッケージ (.spkg)", "Shelf 앱 패키지 (.spkg)", "Paquet d'app Shelf (.spkg)", "Shelf-App-Paket (.spkg)", "Пакет приложения (.spkg)"}},
    {{"Shelf 图标包 (.sipk)", "Shelf 圖示包 (.sipk)", "Shelf Icon Pack (.sipk)", "Shelf アイコンパック (.sipk)", "Shelf 아이콘 팩 (.sipk)", "Pack d'icônes Shelf (.sipk)", "Shelf-Icon-Pack (.sipk)", "Пакет иконок (.sipk)"}},
    {{"版本", "版本", "Version", "バージョン", "버전", "Version", "Version", "Версия"}},
    {{"解压大小", "解壓大小", "Unpacked Size", "展開サイズ", "설치 크기", "Taille extraite", "Größe", "Размер"}},
    {{"安装后立即应用", "安裝後立即套用", "Apply Immediately", "インストール後すぐ適用", "설치 후 바로 적용", "Appliquer après installation", "Sofort anwenden", "Применить сразу"}},
    {{"不支持的安装包格式", "不支援的安裝包格式", "Unsupported package format", "非対応のパッケージ形式", "지원하지 않는 패키지 형식", "Format de paquet non pris en charge", "Nicht unterstütztes Paketformat", "Неподдерживаемый формат"}},
    {{"无法读取安装包", "無法讀取安裝包", "Cannot read package", "パッケージを読み込めません", "패키지를 읽을 수 없음", "Impossible de lire le paquet", "Paket nicht lesbar", "Не удалось прочитать пакет"}},
    {{"无法打开安装包", "無法開啟安裝包", "Cannot open package", "パッケージを開けません", "패키지를 열 수 없음", "Impossible d'ouvrir le paquet", "Paket konnte nicht geöffnet werden", "Не удалось открыть пакет"}},
    {{"安装包包含非法路径", "安裝包包含非法路徑", "Invalid path inside package", "パッケージ内に不正なパスがあります", "패키지에 잘못된 경로 포함", "Chemin invalide dans le paquet", "Ungültiger Pfad im Paket", "Недопустимый путь в пакете"}},
    {{"安装包损坏", "安裝包損壞", "Corrupted package", "パッケージが破損しています", "손상된 패키지", "Paquet corrompu", "Beschädigtes Paket", "Пакет повреждён"}},
    {{"安装包缺少 app.json", "安裝包缺少 app.json", "Package missing app.json", "app.json が見つかりません", "app.json 파일 누락", "app.json manquant", "app.json fehlt", "Отсутствует app.json"}},
    {{"图标包缺少 pack.json", "圖示包缺少 pack.json", "Icon pack missing pack.json", "pack.json が見つかりません", "pack.json 파일 누락", "pack.json manquant", "pack.json fehlt", "Отсутствует pack.json"}},
    {{"安装包清单解析失败", "安裝包清單解析失敗", "Failed to parse package manifest", "マニフェスト解析失敗", "패키지 매니페스트 파싱 실패", "Manifeste invalide", "Manifest-Fehler", "Ошибка манифеста"}},
    {{"无效的安装包 ID", "無效的安裝包 ID", "Invalid package ID", "無効なパッケージ ID", "잘못된 패키지 ID", "ID de paquet invalide", "Ungültige Paket-ID", "Неверный ID пакета"}},
    {{"不允许覆盖系统核心应用", "不允許覆蓋系統核心應用", "Cannot overwrite core system app", "システムアプリは上書き不可", "핵심 시스템 앱 덮어쓰기 불가", "Impossible d'écraser une app système", "System-App kann nicht überschrieben werden", "Нельзя заменить системное приложение"}},
    {{"不允许覆盖系统内置图标包", "不允許覆蓋系統內建圖示包", "Cannot overwrite built-in icon pack", "標準アイコンパックは上書き不可", "기본 아이콘 팩 덮어쓰기 불가", "Impossible d'écraser le pack intégré", "Standard-Pack kann nicht überschrieben werden", "Нельзя заменить встроенную тему"}},
    {{"解压安装失败", "解壓安裝失敗", "Extraction failed", "展開に失敗しました", "설치 압축 해제 실패", "Échec de l'extraction", "Entpacken fehlgeschlagen", "Ошибка распаковки"}},
    {{"按单曲增益", "按單曲增益", "Track Gain", "トラックゲイン", "트랙 게인", "Gain par piste", "Titel-Gain", "По треку"}},
    {{"按专辑增益", "按專輯增益", "Album Gain", "アルバムゲイン", "앨범 게인", "Gain par album", "Album-Gain", "По альбому"}},
    {{"选择艺人", "選擇藝人", "Select Artist", "アーティストを選択", "아티스트 선택", "Choisir un artiste", "Künstler wählen", "Выберите исполнителя"}},
    {{"Compas 主题", "Compas 主題", "Compas Theme", "Compas テーマ", "Compas 테마", "Thème Compas", "Compas-Design", "Тема Compas"}},
    {{"这张专辑没有可播放的歌曲", "這張專輯沒有可播放的歌曲", "No playable tracks in this album", "再生可能な曲がありません", "재생 가능한 곡이 없습니다", "Aucun titre lisible", "Keine spielbaren Titel", "Нет доступных треков"}},
    {{"12月29日 周二", "12月29日 週二", "12/29 Tue", "12月29日 火", "12/29 화", "29/12 Mar", "29.12. Di", "29.12 Вт"}},
    {{"爱听艺人", "愛聽藝人", "Top Artist", "お気に入り", "즐겨듣는 아티스트", "Top artiste", "Top-Künstler", "Топ артист"}},
    {{"艺人主页", "藝人主頁", "Artist Page", "アーティスト", "아티스트 홈", "Page artiste", "Künstlerseite", "Артист"}},
    {{"3 张专辑", "3 張專輯", "3 Albums", "3 アルバム", "앨범 3장", "3 albums", "3 Alben", "3 альбома"}},
    {{"封面背景卡片", "封面背景卡片", "Cover Card", "カバーカード", "커버 카드", "Carte pochette", "Cover-Karte", "Обложка"}},
    {{"半透明卡片", "半透明卡片", "Glass Card", "ガラスカード", "글래스 카드", "Carte verre", "Glas-Karte", "Стекло"}},
    {{"专辑名称", "專輯名稱", "Album", "アルバム名", "앨범명", "Album", "Album", "Альбом"}},
    {{"随机歌曲", "隨機歌曲", "Random Track", "ランダム曲", "랜덤 곡", "Piste aléatoire", "Zufallstitel", "Случайный трек"}},
    {{"此刻响起的一句词", "此刻響起的一句詞", "Live lyric line", "再生中の歌詞", "지금 흐르는 가사", "Paroles en direct", "Aktuelle Textzeile", "Строка текста"}},
    {{"透明悬浮条", "透明懸浮條", "Glass Pill", "フロートバー", "플로팅 바", "Barre verre", "Schwebend", "Панель"}},
    {{"4×1 封面条", "4×1 封面條", "4×1 Cover Bar", "4×1 カバー", "4×1 커버 바", "Barre 4×1", "4×1 Cover", "4×1 Обложка"}},
    {{"未知艺术家", "未知藝術家", "Unknown Artist", "不明なアーティスト", "알 수 없는 아티스트", "Artiste inconnu", "Unbekannter Künstler", "Неизвестный исполнитель"}},
    {{"分离式", "分離式", "Split", "分割", "분리형", "Séparé", "Getrennt", "Раздельный"}},
    {{"合并式", "合併式", "Unified", "統合", "통합형", "Unifié", "Vereint", "Объединённый"}},
    {{"加载更早曲目", "載入更早曲目", "Load Earlier", "前の曲を読み込む", "이전 곡 불러오기", "Charger précédents", "Frühere laden", "Загрузить ранние"}},
    {{"加载更多", "載入更多", "Load More", "さらに読み込む", "더 불러오기", "Charger plus", "Mehr laden", "Загрузить ещё"}},
    {{"正在加载…", "正在載入…", "Loading…", "読み込み中…", "불러오는 중…", "Chargement…", "Wird geladen…", "Загрузка…"}},
    {{"当前播放队列为空\n从歌曲或专辑点歌后会生成队列", "目前播放佇列為空\n從歌曲或專輯點歌後會產生佇列", "Queue is empty\nTap a track or album to start playing", "再生キューは空です\n曲やアルバムから再生してください", "재생 대기열이 비어 있습니다\n곡이나 앨범을 선택해 재생하세요", "File d'attente vide\nLancez un titre ou un album", "Warteschlange leer\nTitel oder Album zum Abspielen wählen", "Очередь пуста\nВыберите трек или альбом"}},
    {{"播放全部曲库歌曲", "播放全部曲庫歌曲", "Play All Library Tracks", "ライブラリの全曲を再生", "라이브러리 전체 재생", "Lire toute la bibliothèque", "Alle Titel abspielen", "Играть всю медиатеку"}},
    {{"6 个", "6 個", "6", "6", "6", "6", "6", "6"}},
    {{"8 个", "8 個", "8", "8", "8", "8", "8", "8"}},
    {{"选择 Dock 第 %d 个应用", "選擇 Dock 第 %d 個應用", "Choose Dock Slot %d", "Dock スロット %d を選択", "Dock 슬롯 %d 선택", "Choisir l'emplacement Dock %d", "Dock-Platz %d wählen", "Выбрать слот Dock %d"}},
    {{"下一页", "下一頁", "Next Page", "次のページ", "다음 페이지", "Page suivante", "Nächste Seite", "Следующая страница"}},
    {{"返回桌面时将挂起并保留最近应用的页面与滚动位置，再次进入可秒开；系统已自动启用 24 MB LZ4 ZRAM 压缩交换空间以支持更多后台留存，并在内存紧张或启动重型应用时自动清退最旧缓存。", "返回桌面時將暫停並保留最近應用的頁面與捲動位置，再次進入可秒開；系統已自動啟用 24 MB LZ4 ZRAM 壓縮交換空間以支援更多背景留存，並在記憶體吃緊或啟動重型應用時自動清退最舊快取。", "Keeps recently used apps suspended in memory for instant resume. Uses 24 MB LZ4 ZRAM compressed swap for higher capacity and automatically evicts oldest pages under memory pressure or when launching heavy apps.", "最近使ったアプリをメモリに保持して瞬時に再開します。24 MB の LZ4 ZRAM スワップを有効化し、メモリ不足時や重いアプリの起動時に古いキャッシュを自動解放します。", "최근 앱을 메모리에 유지해 즉시 재개합니다. 24 MB LZ4 ZRAM 스왑을 활성화하며 메모리 부족이나 무거운 앱 실행 시 오래된 캐시를 자동 해제합니다.", "Garde les applis récentes en mémoire pour une reprise instantanée avec 24 Mo de ZRAM LZ4 et éviction automatique en cas de faible mémoire.", "Hält zuletzt genutzte Apps im Speicher bereit. Nutzt 24 MB LZ4-ZRAM-Swap und gibt älteste Seiten bei Speicherdruck automatisch frei.", "Сохраняет недавние приложения в памяти для мгновенного возврата. Использует 24 МБ LZ4 ZRAM-своп и автоматически очищает старый кэш при нехватке памяти."}},
    /* ---- Input Method & System Update ---- */
    {{"输入法", "輸入法", "Input Method", "入力方式", "입력기", "Méthode de saisie", "Eingabemethode", "Способ ввода"}},
    {{"键盘布局", "鍵盤佈局", "Keyboard Layouts", "キーボード配列", "키보드 레이아웃", "Dispositions du clavier", "Tastaturlayouts", "Раскладки клавиатуры"}},
    {{"默认", "預設", "Default", "既定", "기본", "Par défaut", "Standard", "По умолч."}},
    {{"至少需要保留一种已启用的输入法", "至少需要保留一種已啟用的輸入法", "At least one input method must remain enabled", "少なくとも1つの入力方式を有効にしてください", "최소 하나의 입력기를 활성화해야 합니다", "Au moins une méthode de saisie doit rester activée", "Mindestens eine Eingabemethode muss aktiv bleiben", "Должна остаться хотя бы одна раскладка"}},
    {{"点击项目设为默认输入法，右侧开关控制是否在键盘语言键中启用。", "點擊項目設為預設輸入法，右側開關控制是否在鍵盤語言鍵中啟用。", "Tap an item to set it as default. Use switches to choose which layouts appear on the keyboard switcher.", "項目をタップして既定に設定します。スイッチでキーボード切替に含める配列を選びます。", "항목을 탭해 기본 입력기로 설정하고, 스위치로 키보드 전환 목록을 관리합니다.", "Appuyez pour définir par défaut. Utilisez les interrupteurs pour activer les dispositions.", "Antippen als Standard. Schalter steuern die aktiven Tastaturlayouts.", "Нажмите, чтобы выбрать по умолчанию. Переключатели задают активные раскладки."}},
    {{"系统与更新", "系統與更新", "System & Updates", "システムと更新", "시스템 및 업데이트", "Système et mises à jour", "System & Updates", "Система и обновления"}},
    {{"系统更新", "系統更新", "System Update", "システムアップデート", "시스템 업데이트", "Mise à jour système", "Systemupdate", "Обновление системы"}},
    {{"检查在线更新", "檢查線上更新", "Check for Updates", "更新を確認", "온라인 업데이트 확인", "Vérifier les mises à jour", "Nach Updates suchen", "Проверить обновления"}},
    {{"正在检查更新…", "正在檢查更新…", "Checking for updates…", "更新を確認中…", "업데이트 확인 중…", "Vérification…", "Suche nach Updates…", "Проверка обновлений…"}},
    {{"在线更新", "線上更新", "Online Updates", "オンライン更新", "온라인 업데이트", "Mises à jour en ligne", "Online-Updates", "Онлайн-обновления"}},
    {{"本地升级（TF 卡根目录）", "本地升級（TF 卡根目錄）", "Local Update (TF Card Root)", "ローカル更新（TFカード）", "로컬 업데이트 (TF 카드 루트)", "Mise à jour locale (carte TF)", "Lokales Update (TF-Karte)", "Локальное обновление (TF-карта)"}},
    {{"在线系统更新", "線上系統更新", "Online System Package", "オンラインシステム更新", "온라인 시스템 패키지", "Paquet système en ligne", "Online-Systempaket", "Онлайн-пакет системы"}},
    {{"仅更新系统文件，保留全部数据与设置", "僅更新系統檔案，保留全部資料與設定", "Updates system files only; keeps all data and settings", "システムファイルのみ更新（設定・データ保持）", "시스템 파일만 업데이트(데이터 및 설정 유지)", "Met à jour uniquement le système", "Aktualisiert nur Systemdateien", "Обновляет только системные файлы"}},
    {{"下载并更新", "下載並更新", "Download & Update", "ダウンロードして更新", "다운로드 및 업데이트", "Télécharger et installer", "Laden & aktualisieren", "Скачать и обновить"}},
    {{"在线下载 UPT 固件", "線上線刷 UPT 韌體", "Online UPT Firmware", "オンライン UPT ファームウェア", "온라인 UPT 펌웨어", "Firmware UPT en ligne", "Online-UPT-Firmware", "Онлайн-прошивка UPT"}},
    {{"重大底层更新，下载至根目录后重启进入恢复模式", "重大底層更新，下載至根目錄後重啟進入恢復模式", "Major update; downloads to TF root and reboots to Recovery", "メジャー更新：ルートに保存後リカバリで更新", "메이저 업데이트: 루트에 저장 후 복구 모드로 재부팅", "Mise à jour majeure via mode récupération", "Großes Update über den Recovery-Modus", "Крупное обновление через режим Recovery"}},
    {{"下载 UPT 并重启", "下載 UPT 並重啟", "Download UPT & Reboot", "UPT を取得して再起動", "UPT 다운로드 및 재부팅", "Télécharger UPT", "UPT laden & neu starten", "Скачать UPT и перезагрузить"}},
    {{"本地 UPT 固件更新", "本地 UPT 韌體更新", "Install Local UPT Firmware", "ローカル UPT 更新", "로컬 UPT 펌웨어 설치", "Installer UPT local", "Lokale UPT-Firmware", "Локальная прошивка UPT"}},
    {{"自动校验 TF 卡根目录 r1.upt 并重启进入海贝恢复模式", "自動校驗 TF 卡根目錄 r1.upt 並重啟進入海貝恢復模式", "Verifies r1.upt at TF root and reboots into HiBy Recovery", "TF ルートの r1.upt を検証してリカバリを起動", "TF 루트의 r1.upt를 검증하고 복구 모드로 재부팅", "Vérifie r1.upt et redémarre en récupération", "Prüft r1.upt und startet im Recovery-Modus neu", "Проверяет r1.upt и перезагружает в Recovery"}},
    {{"本地系统更新包 (.sup)", "本地系統更新包 (.sup)", "Install Local System Package (.sup)", "ローカルシステム更新 (.sup)", "로컬 시스템 패키지 (.sup)", "Paquet système local (.sup)", "Lokales Systempaket (.sup)", "Локальный пакет (.sup)"}},
    {{"自动校验 TF 卡根目录更新包，通过后重启安装", "自動校驗 TF 卡根目錄更新包，通過後重啟安裝", "Verifies .sup package at TF root and reboots to install", "TF ルートの .sup を検証して再起動後に適用", "TF 루트의 .sup를 검증하고 재부팅하여 설치", "Vérifie le paquet .sup et redémarre", "Prüft .sup-Paket und startet neu", "Проверяет .sup и перезагружает"}},
    {{"校验并重启", "校驗並重啟", "Verify & Reboot", "検証して再起動", "검증 및 재부팅", "Vérifier", "Prüfen & Neustart", "Проверить"}},
    {{"读取并校验", "讀取並校驗", "Inspect & Verify", "読み込み検証", "읽기 및 검증", "Analyser", "Prüfen", "Проверить"}},
    {{"立即重启安装", "立即重啟安裝", "Reboot & Install", "今すぐ再起動", "지금 재부팅 설치", "Redémarrer", "Neu starten", "Перезагрузить"}},
    {{"校验并更新", "校驗並更新", "Verify & Update", "検証して更新", "검증 및 업데이트", "Installer", "Aktualisieren", "Обновить"}},
    {{"正在下载系统更新包…", "正在下載系統更新包…", "Downloading system update…", "システム更新をダウンロード中…", "시스템 업데이트 다운로드 중…", "Téléchargement de la mise à jour…", "Systemupdate wird geladen…", "Загрузка обновления…"}},
    {{"正在下载 UPT 固件包…", "正在下載 UPT 韌體包…", "Downloading UPT firmware…", "UPT ファームウェアをダウンロード中…", "UPT 펌웨어 다운로드 중…", "Téléchargement du firmware UPT…", "UPT-Firmware wird geladen…", "Загрузка прошивки UPT…"}},
    {{"正在解压并校验…", "正在解壓並校驗…", "Extracting & verifying…", "展開・検証中…", "압축 해제 및 검증 중…", "Extraction et vérification…", "Entpacken & Prüfen…", "Распаковка и проверка…"}},
    {{"正在校验文件完整性…", "正在校驗檔案完整性…", "Verifying file integrity…", "整合性を検証中…", "파일 무결성 검증 중…", "Vérification de l'intégrité…", "Integrität wird geprüft…", "Проверка целостности…"}},
    {{"正在校验 UPT 固件…", "正在校驗 UPT 韌體…", "Verifying UPT firmware…", "UPT ファイルを検証中…", "UPT 펌웨어 검증 중…", "Vérification du firmware UPT…", "UPT-Firmware wird geprüft…", "Проверка прошивки UPT…"}},
    {{"更新完成，正在重启…", "更新完成，正在重啟…", "Update complete, rebooting…", "更新完了、再起動します…", "업데이트 완료, 재부팅 중…", "Terminé, redémarrage…", "Fertig, Neustart…", "Готово, перезагрузка…"}},
    {{"正在进入海贝恢复模式…", "正在進入海貝恢復模式…", "Entering HiBy Recovery…", "リカバリモードへ移行中…", "복구 모드로 진입 중…", "Démarrage en récupération…", "Recovery-Modus wird gestartet…", "Вход в режим Recovery…"}},
    {{"请先检查在线更新", "請先檢查線上更新", "Check for updates first", "先に更新を確認してください", "먼저 온라인 업데이트를 확인하세요", "Vérifiez d'abord les mises à jour", "Zuerst nach Updates suchen", "Сначала проверьте обновления"}},
    {{"未找到在线更新清单 (HTTP 404)", "未找到線上更新清單 (HTTP 404)", "Update manifest not found (HTTP 404)", "更新マニフェストが見つかりません (404)", "업데이트 매니페스트 없음 (404)", "Manifeste introuvable (404)", "Update-Manifest nicht gefunden (404)", "Манифест не найден (404)"}},
    {{"无法连接更新服务器，请检查网络连接", "無法連接更新伺服器，請檢查網路連線", "Cannot reach update server. Check Wi-Fi or proxy.", "更新サーバーに接続できません", "업데이트 서버에 연결할 수 없습니다", "Impossible de joindre le serveur", "Updateserver nicht erreichbar", "Нет связи с сервером обновлений"}},
    {{"未找到 r1.upt 固件文件", "未找到 r1.upt 韌體檔案", "r1.upt not found", "r1.upt が見つかりません", "r1.upt 파일을 찾을 수 없습니다", "r1.upt introuvable", "r1.upt nicht gefunden", "r1.upt не найден"}},
    {{"TF 卡根目录未找到 r1.upt", "TF 卡根目錄未找到 r1.upt", "r1.upt not found at TF card root", "TF ルートに r1.upt がありません", "TF 카드 루트에 r1.upt가 없습니다", "r1.upt introuvable à la racine TF", "r1.upt nicht im TF-Stammverzeichnis", "r1.upt не найден в корне TF"}},
    {{"UPT 文件大小异常，可能已损坏", "UPT 檔案大小異常，可能已損壞", "Invalid UPT file size", "UPT ファイルサイズが不正です", "UPT 파일 크기가 올바르지 않습니다", "Taille du fichier UPT invalide", "Ungültige UPT-Dateigröße", "Некорректный размер UPT"}},
    {{"无法读取 r1.upt 文件", "無法讀取 r1.upt 檔案", "Cannot read r1.upt", "r1.upt を読み込めません", "r1.upt를 읽을 수 없습니다", "Impossible de lire r1.upt", "r1.upt kann nicht gelesen werden", "Не удалось прочитать r1.upt"}},
    {{"无法读取 UPT 文件头", "無法讀取 UPT 檔案頭", "Cannot read UPT header", "UPT ヘッダを読み込めません", "UPT 헤더를 읽을 수 없습니다", "En-tête UPT illisible", "UPT-Header unlesbar", "Не читается заголовок UPT"}},
    {{"无效的 UPT 格式（缺少 ISO9660 文件头）", "無效的 UPT 格式（缺少 ISO9660 檔案頭）", "Invalid UPT format (missing ISO9660 header)", "無効な UPT 形式です", "잘못된 UPT 형식입니다", "Format UPT invalide", "Ungültiges UPT-Format", "Неверный формат UPT"}},
    {{"不是有效的海贝 R1 UPT 升级包", "不是有效的海貝 R1 UPT 升級包", "Not a valid HiBy R1 UPT package", "有効な HiBy R1 UPT ではありません", "유효한 HiBy R1 UPT 패키지가 아닙니다", "Paquet HiBy R1 UPT invalide", "Kein gültiges HiBy R1 UPT-Paket", "Неверный пакет HiBy R1 UPT"}},
    {{"TF 卡根目录未找到系统更新包 (.sup)", "TF 卡根目錄未找到系統更新包 (.sup)", "No .sup update package found at TF root", "TF ルートに .sup 更新包がありません", "TF 루트에 .sup 업데이트 패키지가 없습니다", "Aucun paquet .sup à la racine TF", "Kein .sup-Paket im TF-Stammverzeichnis", "Пакет .sup не найден в корне TF"}},
    {{"更新包包含不允许修改的路径", "更新包包含不允許修改的路徑", "Package contains disallowed path", "許可されていないパスが含まれています", "허용되지 않은 경로가 포함되어 있습니다", "Chemin non autorisé dans le paquet", "Unzulässiger Pfad im Paket", "Запрещённый путь в пакете"}},
    {{"更新包缺少 update.json 清单", "更新包缺少 update.json 清單", "Package missing update.json", "update.json が見つかりません", "update.json 파일 누락", "update.json manquant", "update.json fehlt", "Отсутствует update.json"}},
    {{"更新包清单解析失败", "更新包清單解析失敗", "Failed to parse update.json", "update.json の解析に失敗しました", "update.json 파싱 실패", "Échec de lecture d'update.json", "update.json fehlerhaft", "Ошибка чтения update.json"}},
    {{"不是有效的 Shelf 系统更新包", "不是有效的 Shelf 系統更新包", "Not a valid Shelf system package", "有効な Shelf 更新パッケージではありません", "유효한 Shelf 시스템 패키지가 아닙니다", "Paquet système Shelf invalide", "Kein gültiges Shelf-Systempaket", "Неверный системный пакет Shelf"}},
    {{"更新包文件不完整", "更新包檔案不完整", "Incomplete update package", "更新パッケージが不完全です", "업데이트 패키지가 불완전합니다", "Paquet incomplet", "Unvollständiges Paket", "Неполный пакет"}},
    {{"更新包文件校验失败 (SHA-256)", "更新包檔案校驗失敗 (SHA-256)", "File checksum mismatch (SHA-256)", "SHA-256 チェックサム不一致", "파일 SHA-256 검증 실패", "Échec SHA-256", "SHA-256-Prüffehler", "Ошибка SHA-256"}},
    {{"更新包校验或解压失败", "更新包校驗或解壓失敗", "Verification or extraction failed", "検証または展開に失敗しました", "검증 또는 압축 해제 실패", "Échec de vérification", "Prüfung fehlgeschlagen", "Ошибка проверки"}},
    {{"写入系统文件失败", "寫入系統檔案失敗", "Failed to write system files", "システムファイルの書き込みに失敗", "시스템 파일 쓰기 실패", "Échec d'écriture système", "Schreibfehler", "Ошибка записи"}},
    {{"没有可用的在线系统更新", "沒有可用的線上系統更新", "No online system update available", "利用可能なシステム更新はありません", "사용 가능한 온라인 업데이트 없음", "Aucune mise à jour disponible", "Kein Online-Update verfügbar", "Нет онлайн-обновлений"}},
    {{"没有可用的在线 UPT 固件", "沒有可用的線上 UPT 韌體", "No online UPT firmware available", "利用可能な UPT 韌体はありません", "사용 가능한 UPT 펌웨어 없음", "Aucun firmware UPT disponible", "Keine UPT-Firmware verfügbar", "Нет прошивки UPT"}},
    {{"已取消更新", "已取消更新", "Update cancelled", "更新をキャンセルしました", "업데이트가 취소되었습니다", "Mise à jour annulée", "Update abgebrochen", "Обновление отменено"}},
    {{"下载系统更新包失败", "下載系統更新包失敗", "Failed to download system update", "ダウンロードに失敗しました", "업데이트 다운로드 실패", "Échec du téléchargement", "Download fehlgeschlagen", "Ошибка загрузки"}},
    {{"下载校验失败 (SHA-256 不匹配)", "下載校驗失敗 (SHA-256 不符)", "Download checksum mismatch (SHA-256)", "ダウンロードの検証に失敗しました", "다운로드 SHA-256 불일치", "Somme SHA-256 incorrecte", "SHA-256 stimmt nicht überein", "Несовпадение SHA-256"}},
    {{"下载 UPT 固件失败", "下載 UPT 韌體失敗", "Failed to download UPT firmware", "UPT のダウンロードに失敗しました", "UPT 펌웨어 다운로드 실패", "Échec du téléchargement UPT", "UPT-Download fehlgeschlagen", "Ошибка загрузки UPT"}},
    {{"UPT 固件校验失败 (SHA-256 不匹配)", "UPT 韌體校驗失敗 (SHA-256 不符)", "UPT checksum mismatch (SHA-256)", "UPT の検証に失敗しました", "UPT SHA-256 불일치", "Échec SHA-256 UPT", "UPT SHA-256-Fehler", "Ошибка SHA-256 UPT"}},
    {{"保存 r1.upt 到 TF 卡失败", "儲存 r1.upt 到 TF 卡失敗", "Failed to save r1.upt to TF card", "r1.upt の保存に失敗しました", "TF 카드에 r1.upt 저장 실패", "Échec d'enregistrement de r1.upt", "Speichern von r1.upt fehlgeschlagen", "Не удалось сохранить r1.upt"}},
    {{"未检测到海贝 OTA 分区 (mtd5)", "未偵測到海貝 OTA 分區 (mtd5)", "HiBy OTA partition (mtd5) not found", "OTA パーティション (mtd5) 未検出", "HiBy OTA 파티션(mtd5) 없음", "Partition OTA (mtd5) introuvable", "OTA-Partition (mtd5) nicht gefunden", "Раздел OTA (mtd5) не найден"}},
    {{"无法打开 OTA 分区 (/dev/mtd5)", "無法開啟 OTA 分區 (/dev/mtd5)", "Cannot open /dev/mtd5", "/dev/mtd5 を開けません", "/dev/mtd5 열기 실패", "Impossible d'ouvrir /dev/mtd5", "/dev/mtd5 nicht öffenbar", "Не открыть /dev/mtd5"}},
    {{"写入恢复模式引导标志失败", "寫入恢復模式引導標誌失敗", "Failed to write recovery boot flag", "リカバリフラグの書き込み失敗", "복구 부팅 플래그 쓰기 실패", "Échec du drapeau de récupération", "Recovery-Flag fehlgeschlagen", "Ошибка флага Recovery"}},
    {{"校验失败", "校驗失敗", "Verification Failed", "検証失敗", "검증 실패", "Échec de vérification", "Prüfung fehlgeschlagen", "Ошибка проверки"}},
    {{"更新失败", "更新失敗", "Update Failed", "更新失敗", "업데이트 실패", "Échec de mise à jour", "Update fehlgeschlagen", "Ошибка обновления"}},
    {{"确认重启进入恢复模式", "確認重啟進入恢復模式", "Reboot into Recovery?", "リカバリモードで再起動", "복구 모드로 재부팅", "Redémarrer en récupération ?", "In Recovery neu starten?", "Перезагрузить в Recovery?"}},
    {{"确认安装系统更新", "確認安裝系統更新", "Install System Update?", "システム更新をインストール", "시스템 업데이트 설치", "Installer la mise à jour ?", "Systemupdate installieren?", "Установить обновление?"}},
    {{"极小", "極小", "XS", "極小", "매우 작게", "TP", "XS", "Оч. мал."}},
    {{"合并显示", "合併顯示", "Combined", "結合表示", "통합 표시", "Combiné", "Kombiniert", "Вместе"}},
    {{"当前已是最新版本", "目前已是最新版本", "Your system is up to date", "最新バージョンです", "최신 버전입니다", "Votre système est à jour", "System ist aktuell", "Установлена последняя версия"}},
    {{"重大固件更新", "重大韌體更新", "Major Firmware Update", "メジャーファームウェア更新", "메이저 펌웨어 업데이트", "Mise à jour majeure", "Großes Firmware-Update", "Крупное обновление"}},
    {{"重新检查", "重新檢查", "Check Again", "再確認", "다시 확인", "Vérifier à nouveau", "Erneut prüfen", "Проверить снова"}},
    {{"此次为重大更新，下载完成后需要重启进入设备恢复界面刷写固件。此过程中请勿关机或拔出内存卡。", "此次為重大更新，下載完成後需要重啟進入裝置恢復介面刷寫韌體。此過程中請勿關機或拔出記憶卡。", "This is a major update. The device will reboot into Recovery Mode to flash the firmware. Do not power off or remove the TF card during this process.", "これはメジャー更新です。ダウンロード後、リカバリ画面で再起動してファームウェアを書き込みます。処理中は電源を切ったり、メモリカードを抜いたりしないでください。", "메이저 업데이트입니다. 다운로드 후 복구 화면으로 재부팅하여 펌웨어를 설치합니다. 진행 중 전원을 끄거나 메모리 카드를 제거하지 마세요.", "Mise à jour majeure : l'appareil redémarrera en mode récupération. N'éteignez pas l'appareil et ne retirez pas la carte TF.", "Großes Update: Das Gerät startet im Recovery-Modus neu. Schalten Sie das Gerät nicht aus und entfernen Sie nicht die TF-Karte.", "Крупное обновление: устройство перезагрузится в режим Recovery. Не выключайте питание и не извлекайте карту памяти."}},
    {{"此次仅更新系统文件，保留您的数据与设置。更新完成后设备即将自动重启。", "此次僅更新系統檔案，保留您的資料與設定。更新完成後裝置即將自動重啟。", "Updates system files only while keeping all your data and settings. Your device will restart automatically when ready.", "システムファイルのみを更新し、データと設定は保持されます。完了すると自動的に再起動します。", "시스템 파일만 업데이트되며 데이터와 설정은 유지됩니다. 완료 후 기기가 자동으로 재부팅됩니다.", "Met à jour uniquement les fichiers système. L'appareil redémarrera automatiquement.", "Aktualisiert nur Systemdateien. Das Gerät startet anschließend automatisch neu.", "Обновляет только системные файлы. Устройство автоматически перезагрузится."}},
    {{"重启进入设备恢复界面后将自动刷写固件，此过程中请勿关机或拔出内存卡。", "重啟進入裝置恢復介面後將自動刷寫韌體，此過程中請勿關機或拔出記憶卡。", "The device will reboot into Recovery Mode to flash the firmware. Do not power off or remove the TF card during this process.", "リカバリ画面で自動的にファームウェアを書き込みます。処理中は電源を切ったり、メモリカードを抜いたりしないでください。", "복구 화면으로 재부팅 후 자동으로 펌웨어를 설치합니다. 진행 중 전원을 끄거나 메모리 카드를 제거하지 마세요.", "Le firmware sera flashé en mode récupération. N'éteignez pas l'appareil et ne retirez pas la carte TF.", "Die Firmware wird im Recovery-Modus installiert. Nicht ausschalten und TF-Karte nicht entfernen.", "Прошивка будет установлена в режиме Recovery. Не выключайте питание и не извлекайте карту памяти."}},
    {{"校验通过后将安装系统文件，完成后设备即将自动重启。", "校驗通過後將安裝系統檔案，完成後裝置即將自動重啟。", "After verification, system files will be installed and the device will restart automatically.", "検証後にシステムファイルを適用し、完了すると自動的に再起動します。", "검증 후 시스템 파일이 설치되며 완료되면 기기가 자동으로 재부팅됩니다.", "Après vérification, le système sera mis à jour puis l'appareil redémarrera.", "Nach der Prüfung werden die Systemdateien installiert und das Gerät neu gestartet.", "После проверки файлы будут установлены и устройство перезагрузится."}},
    /* ---- Uninstall ShelfOS & Multi-boot manager ---- */
    {{"卸载ShelfOS", "卸載ShelfOS", "Uninstall ShelfOS", "ShelfOSをアンインストール", "ShelfOS 제거", "Désinstaller ShelfOS", "ShelfOS deinstallieren", "Удалить ShelfOS"}},
    {{"重新安装其他系统", "重新安裝其他系統", "Reinstall another system", "別のシステムを再インストール", "다른 시스템 재설치", "Réinstaller un autre système", "Anderes System neu installieren", "Установить другую систему"}},
    {{"多启动", "多重開機", "Multi-boot", "マルチブート", "멀티부트", "Multi-démarrage", "Multi-Boot", "Мультизагрузка"}},
    {{"管理与更新其它系统", "管理與更新其他系統", "Manage and update other systems", "他のシステムを管理・更新", "다른 시스템 관리 및 업데이트", "Gérer et mettre à jour d'autres systèmes", "Andere Systeme verwalten und aktualisieren", "Управление и обновление других систем"}},
    {{"您可以卸载ShelfOS，并重新安装其他的主流系统。卸载ShelfOS后，ShelfOS数据会被清除，但是您的歌曲、图片等资源不会消失。您也可以将其他第三方固件放置到TF卡根目录，并按住音量上键和开机键，来覆盖安装ShelfOS。", "您可以卸載ShelfOS，並重新安裝其他的主流系統。卸載ShelfOS後，ShelfOS資料會被清除，但是您的歌曲、圖片等資源不會消失。您也可以將其他第三方韌體放到TF卡根目錄，並按住音量上鍵和開機鍵，來覆蓋安裝ShelfOS。", "You can uninstall ShelfOS and reinstall another mainstream system. Uninstalling ShelfOS clears ShelfOS data, but your songs, pictures, and other media stay. You can also copy another third-party firmware to the TF card root, then hold Volume Up and Power to overwrite-install ShelfOS.", "ShelfOSをアンインストールし、他の主要なシステムを再インストールできます。ShelfOSのデータは削除されますが、楽曲や画像などのメディアは残ります。また、他のサードパーティ製ファームウェアをTFカードのルートに置き、音量アップと電源キーを押したままにしてShelfOSを上書きインストールすることもできます。", "ShelfOS를 제거하고 다른 주요 시스템을 다시 설치할 수 있습니다. ShelfOS 데이터는 삭제되지만 음악, 사진 등 미디어는 유지됩니다. 다른 서드파티 펌웨어를 TF 카드 루트에 복사한 뒤 볼륨 업과 전원 키를 누른 상태로 부팅하면 ShelfOS를 덮어쓸 수도 있습니다.", "Vous pouvez désinstaller ShelfOS et réinstaller un autre système courant. Vos musiques, photos et autres médias sont conservés. Vous pouvez aussi placer un autre firmware tiers à la racine de la carte TF, puis maintenir Volume + et Marche/Arrêt pour réinstaller ShelfOS par-dessus.", "Sie können ShelfOS deinstallieren und ein anderes gängiges System neu installieren. Ihre Musik, Bilder und sonstigen Medien bleiben erhalten. Alternativ können Sie eine andere Drittanbieter-Firmware ins TF-Karten-Stammverzeichnis kopieren und beim Einschalten Lauter + Ein/Aus gedrückt halten, um ShelfOS zu überschreiben.", "Вы можете удалить ShelfOS и установить другую основную систему. Музыка, изображения и другие файлы сохранятся. Также можно скопировать стороннюю прошивку в корень TF-карты и зажать «Громкость +» и питание, чтобы переустановить ShelfOS поверх."}},
    {{"替换为原厂HibyOS", "替換為原廠HibyOS", "Replace with stock HibyOS", "純正HibyOSに置き換え", "순정 HibyOS로 교체", "Remplacer par HibyOS d'origine", "Durch Original-HibyOS ersetzen", "Заменить на заводскую HibyOS"}},
    {{"替换为Compas", "替換為Compas", "Replace with Compas", "Compasに置き換え", "Compas로 교체", "Remplacer par Compas", "Durch Compas ersetzen", "Заменить на Compas"}},
    {{"替换为SonixOS", "替換為SonixOS", "Replace with SonixOS", "SonixOSに置き換え", "SonixOS로 교체", "Remplacer par SonixOS", "Durch SonixOS ersetzen", "Заменить на SonixOS"}},
    {{"替换为Rockbox Host", "替換為Rockbox Host", "Replace with Rockbox Host", "Rockbox Hostに置き換え", "Rockbox Host로 교체", "Remplacer par Rockbox Host", "Durch Rockbox Host ersetzen", "Заменить на Rockbox Host"}},
    {{"准备重新安装", "準備重新安裝", "Prepare Reinstall", "再インストールの準備", "재설치 준비", "Préparer la réinstallation", "Neuinstallation vorbereiten", "Подготовка к переустановке"}},
    {{"您即将要安装的是", "您即將要安裝的是", "You are about to install", "インストールするシステム", "설치할 시스템", "Vous allez installer", "Sie installieren gleich", "Вы собираетесь установить"}},
    {{"继续", "繼續", "Continue", "続行", "계속", "Continuer", "Weiter", "Продолжить"}},
    {{"卸载ShelfOS后，您的ShelfOS数据不会被保存。在卸载前，您可以开启开发者选项中的USB 大容量存储模式，并备份.Firmware中的数据。", "卸載ShelfOS後，您的ShelfOS資料不會被保存。在卸載前，您可以開啟開發者選項中的USB 大容量儲存模式，並備份.Firmware中的資料。", "Uninstalling ShelfOS will not keep your ShelfOS data. Before uninstalling, you can enable USB Mass Storage in Developer options and back up the data in .Firmware.", "ShelfOSをアンインストールすると、ShelfOSのデータは保存されません。事前に開発者オプションのUSB大容量ストレージモードを有効にし、.Firmware内のデータをバックアップしてください。", "ShelfOS를 제거하면 ShelfOS 데이터는 저장되지 않습니다. 제거 전에 개발자 옵션의 USB 대용량 저장소 모드를 켜고 .Firmware의 데이터를 백업하세요.", "La désinstallation de ShelfOS ne conservera pas vos données ShelfOS. Avant de désinstaller, activez le mode Stockage de masse USB dans les Options développeur et sauvegardez les données de .Firmware.", "Beim Deinstallieren von ShelfOS werden Ihre ShelfOS-Daten nicht gespeichert. Aktivieren Sie vorher in den Entwickleroptionen den USB-Massenspeichermodus und sichern Sie die Daten in .Firmware.", "При удалении ShelfOS его данные не сохранятся. Перед удалением включите режим USB-накопителя в «Для разработчиков» и сохраните данные из .Firmware."}},
    {{"安装被拒绝", "安裝被拒絕", "Installation Denied", "インストール拒否", "설치 거부됨", "Installation refusée", "Installation abgelehnt", "Установка отклонена"}},
    {{"请将设备电量充至30%以上。", "請將裝置電量充至30%以上。", "Charge the device to at least 30%.", "デバイスを30%以上充電してください。", "기기를 30% 이상 충전하세요.", "Chargez l'appareil à au moins 30 %.", "Laden Sie das Gerät auf mindestens 30 % auf.", "Зарядите устройство не менее чем до 30 %."}},
    {{"确保您的存储卡剩余100MB以上的剩余空间。", "確保您的記憶卡剩餘100MB以上的空間。", "Make sure your memory card has more than 100 MB of free space.", "メモリーカードの空き容量を100MB以上確保してください。", "메모리 카드에 100MB 이상의 여유 공간이 필요합니다.", "Assurez-vous qu'il reste plus de 100 Mo d'espace libre sur la carte mémoire.", "Stellen Sie sicher, dass auf der Speicherkarte mehr als 100 MB frei sind.", "Убедитесь, что на карте памяти свободно более 100 МБ."}},
    {{"感谢使用，再见！", "感謝使用，再見！", "Thank you for using ShelfOS. Goodbye!", "ご利用ありがとうございました。さようなら！", "사용해 주셔서 감사합니다. 안녕히 가세요!", "Merci d'avoir utilisé ShelfOS. Au revoir !", "Danke für die Nutzung von ShelfOS. Auf Wiedersehen!", "Спасибо за использование ShelfOS. До свидания!"}},
    {{"系统将在下载对应固件后\n自动重新启动。", "系統將在下載對應韌體後\n自動重新啟動。", "The system will download the\nfirmware and restart automatically.", "対応ファームウェアをダウンロード後、\n自動的に再起動します。", "해당 펌웨어를 다운로드한 후\n자동으로 재시작합니다.", "Le système téléchargera le firmware\npuis redémarrera automatiquement.", "Das System lädt die Firmware herunter\nund startet anschließend neu.", "Система загрузит прошивку\nи автоматически перезагрузится."}},
    {{"正在下载固件，已完成0%", "正在下載韌體，已完成0%", "Downloading firmware, 0% complete", "ファームウェアをダウンロード中、完了 0%", "펌웨어 다운로드 중, 완료 0%", "Téléchargement du firmware, 0 %", "Firmware wird heruntergeladen, 0 %", "Загрузка прошивки, выполнено 0 %"}},
    {{"正在下载固件，已完成%d%%", "正在下載韌體，已完成%d%%", "Downloading firmware, %d%% complete", "ファームウェアをダウンロード中、完了 %d%%", "펌웨어 다운로드 중, %d%% 완료", "Téléchargement du firmware, %d %%", "Firmware wird heruntergeladen, %d %%", "Загрузка прошивки, выполнено %d %%"}},
    {{"正在校验固件...", "正在校驗韌體...", "Verifying firmware...", "ファームウェアを検証中...", "펌웨어 확인 중...", "Vérification du firmware...", "Firmware wird geprüft...", "Проверка прошивки..."}},
    {{"正在进入恢复模式…", "正在進入恢復模式…", "Entering recovery mode…", "リカバリーモードへ移行中…", "복구 모드로 진입 중…", "Entrée en mode récupération…", "Wechsel in den Recovery-Modus…", "Вход в режим восстановления…"}},
    {{"我们深知当前固件有较多缺陷。如果有任何想法或问题，欢迎前往Github提出issue。", "我們深知目前韌體有較多缺陷。如果有任何想法或問題，歡迎前往Github提出issue。", "We know the current firmware still has many rough edges. If you have ideas or find issues, feel free to open an issue on GitHub.", "現在のファームウェアにはまだ多くの課題があります。ご意見や不具合があれば、GitHubでissueを作成してください。", "현재 펌웨어에는 아직 개선할 점이 많습니다. 의견이나 문제가 있다면 GitHub에 issue를 남겨 주세요.", "Le firmware actuel comporte encore de nombreux défauts. Pour toute idée ou problème, n'hésitez pas à ouvrir une issue sur GitHub.", "Die aktuelle Firmware hat noch viele Schwächen. Bei Ideen oder Problemen erstelle gern ein Issue auf GitHub.", "В текущей прошивке ещё много недостатков. Если есть идеи или проблемы, создайте issue на GitHub."}},
    {{"原厂 HibyOS", "原廠 HibyOS", "Stock HibyOS", "純正HibyOS", "순정 HibyOS", "HibyOS d'origine", "Original-HibyOS", "Заводская HibyOS"}},
    {{"安装系统被意外终止", "安裝系統被意外終止", "System installation was interrupted", "システムのインストールが中断されました", "시스템 설치가 중단되었습니다", "L'installation du système a été interrompue", "Systeminstallation wurde unterbrochen", "Установка системы была прервана"}},
    {{"安装系统被意外终止，您的系统没有发生改动。", "安裝系統被意外終止，您的系統沒有發生變動。", "System installation was interrupted. Your system was not changed.", "システムのインストールが中断されました。システムは変更されていません。", "시스템 설치가 중단되었습니다. 시스템은 변경되지 않았습니다.", "L'installation du système a été interrompue. Votre système n'a pas été modifié.", "Systeminstallation wurde unterbrochen. Ihr System wurde nicht verändert.", "Установка системы была прервана. Система не была изменена."}},
    {{"下载更新包失败，请检查网络连接。", "下載更新包失敗，請檢查網路連線。", "Failed to download the update. Check your network connection.", "更新パッケージのダウンロードに失敗しました。ネットワーク接続を確認してください。", "업데이트 패키지 다운로드에 실패했습니다. 네트워크 연결을 확인하세요.", "Échec du téléchargement de la mise à jour. Vérifiez la connexion réseau.", "Herunterladen des Update-Pakets fehlgeschlagen. Prüfen Sie die Netzwerkverbindung.", "Не удалось загрузить пакет обновления. Проверьте сетевое подключение."}},
    {{"获取版本信息失败，请检查网络连接。", "取得版本資訊失敗，請檢查網路連線。", "Failed to get version info. Check your network connection.", "バージョン情報の取得に失敗しました。ネットワーク接続を確認してください。", "버전 정보를 가져오지 못했습니다. 네트워크 연결을 확인하세요.", "Impossible d'obtenir les informations de version. Vérifiez la connexion réseau.", "Versionsinformationen konnten nicht geladen werden. Prüfen Sie die Netzwerkverbindung.", "Не удалось получить сведения о версии. Проверьте сетевое подключение."}},
    {{"校验失败，请重试。", "校驗失敗，請重試。", "Verification failed. Please try again.", "検証に失敗しました。もう一度お試しください。", "검증에 실패했습니다. 다시 시도하세요.", "Échec de la vérification. Veuillez réessayer.", "Überprüfung fehlgeschlagen. Bitte erneut versuchen.", "Ошибка проверки. Повторите попытку."}},
    {{"无法进入恢复模式，请重试。", "無法進入恢復模式，請重試。", "Unable to enter recovery mode. Please try again.", "リカバリーモードに入れません。もう一度お試しください。", "복구 모드로 진입할 수 없습니다. 다시 시도하세요.", "Impossible d'entrer en mode récupération. Veuillez réessayer.", "Recovery-Modus konnte nicht gestartet werden. Bitte erneut versuchen.", "Не удалось войти в режим восстановления. Повторите попытку."}},
    {{"无法写入安装状态，请重试。", "無法寫入安裝狀態，請重試。", "Could not save installation state. Please try again.", "インストール状態を保存できませんでした。もう一度お試しください。", "설치 상태를 저장할 수 없습니다. 다시 시도하세요.", "Impossible d'enregistrer l'état d'installation. Veuillez réessayer.", "Installationsstatus konnte nicht gespeichert werden. Bitte erneut versuchen.", "Не удалось сохранить состояние установки. Повторите попытку."}},
    {{"无法启动安装任务，请重试。", "無法啟動安裝工作，請重試。", "Could not start installation. Please try again.", "インストールを開始できませんでした。もう一度お試しください。", "설치 작업을 시작할 수 없습니다. 다시 시도하세요.", "Impossible de démarrer l'installation. Veuillez réessayer.", "Installation konnte nicht gestartet werden. Bitte erneut versuchen.", "Не удалось запустить установку. Повторите попытку."}},
    {{"无法启动版本检查，请重试。", "無法啟動版本檢查，請重試。", "Could not start version check. Please try again.", "バージョン確認を開始できませんでした。もう一度お試しください。", "버전 확인을 시작할 수 없습니다. 다시 시도하세요.", "Impossible de démarrer la vérification. Veuillez réessayer.", "Versionsprüfung konnte nicht gestartet werden. Bitte erneut versuchen.", "Не удалось запустить проверку версии. Повторите попытку."}},
    {{"ShelfOS支持与其它系统并存启动。开机时按下音量减和开机键，即可进入到多启动菜单，并选择默认启动的操作系统。注意，这些系统为了兼容多启动框架，可能已经做了一定的修改。", "ShelfOS支援與其他系統並存啟動。開機時按下音量減和開機鍵，即可進入多啟動選單，並選擇預設啟動的作業系統。注意，這些系統為了相容多啟動框架，可能已經做了一定的修改。", "ShelfOS can boot alongside other systems. Hold Volume Down and Power at startup to open the multi-boot menu and choose the default system. Note that these systems may have been modified to work with the multi-boot framework.", "ShelfOSは他のシステムと共存して起動できます。起動時に音量ダウンと電源キーを押すと、マルチブートメニューから既定のシステムを選択できます。これらのシステムはマルチブート対応のため、一部変更されている場合があります。", "ShelfOS는 다른 시스템과 함께 부팅할 수 있습니다. 부팅 시 볼륨 다운과 전원 키를 누르면 멀티부트 메뉴에서 기본 시스템을 선택할 수 있습니다. 이 시스템들은 멀티부트 프레임워크 호환을 위해 일부 수정되었을 수 있습니다.", "ShelfOS peut démarrer avec d'autres systèmes. Maintenez Volume - et Marche/Arrêt au démarrage pour ouvrir le menu multi-démarrage et choisir le système par défaut. Ces systèmes ont pu être modifiés pour fonctionner avec le multi-démarrage.", "ShelfOS kann neben anderen Systemen starten. Halten Sie beim Einschalten Leiser und Ein/Aus gedrückt, um das Multi-Boot-Menü zu öffnen und das Standardsystem zu wählen. Diese Systeme wurden ggf. für das Multi-Boot-Framework angepasst.", "ShelfOS может работать вместе с другими системами. Удерживайте «Громкость −» и питание при включении, чтобы открыть меню мультизагрузки и выбрать систему по умолчанию. Эти системы могли быть изменены для работы с мультизагрузкой."}},
    {{"已安装的系统", "已安裝的系統", "Installed systems", "インストール済み", "설치된 시스템", "Systèmes installés", "Installierte Systeme", "Установленные системы"}},
    {{"可用", "可用", "Available", "利用可能", "사용 가능", "Disponibles", "Verfügbar", "Доступные"}},
    {{"已安装版本", "已安裝版本", "Installed version", "インストール済みバージョン", "설치된 버전", "Version installée", "Installierte Version", "Установленная версия"}},
    {{"当前版本已是最新。", "目前版本已是最新。", "You are on the latest version.", "現在のバージョンは最新です。", "현재 최신 버전입니다.", "La version actuelle est à jour.", "Die aktuelle Version ist auf dem neuesten Stand.", "Установлена последняя версия."}},
    {{"%s可用", "%s可用", "%s available", "%s が利用可能", "%s 사용 가능", "%s disponible", "%s verfügbar", "Доступно: %s"}},
    {{"未知", "未知", "Unknown", "不明", "알 수 없음", "Inconnu", "Unbekannt", "Неизвестно"}},
    {{"删除Compas", "刪除Compas", "Remove Compas", "Compasを削除", "Compas 제거", "Supprimer Compas", "Compas entfernen", "Удалить Compas"}},
    {{"删除SonixOS", "刪除SonixOS", "Remove SonixOS", "SonixOSを削除", "SonixOS 제거", "Supprimer SonixOS", "SonixOS entfernen", "Удалить SonixOS"}},
    {{"删除Rockbox", "刪除Rockbox", "Remove Rockbox", "Rockboxを削除", "Rockbox 제거", "Supprimer Rockbox", "Rockbox entfernen", "Удалить Rockbox"}},
    {{"删除GabagoolOS", "刪除GabagoolOS", "Remove GabagoolOS", "GabagoolOSを削除", "GabagoolOS 제거", "Supprimer GabagoolOS", "GabagoolOS entfernen", "Удалить GabagoolOS"}},
    {{"已下载%.1fMB，共%.0fMB", "已下載%.1fMB，共%.0fMB", "Downloaded %.1f MB of %.0f MB", "ダウンロード済み %.1fMB / 合計 %.0fMB", "다운로드 %.1fMB / 총 %.0fMB", "Téléchargé %.1f Mo sur %.0f Mo", "%.1f MB von %.0f MB heruntergeladen", "Загружено %.1f МБ из %.0f МБ"}},
    {{"更新完成", "更新完成", "Update complete", "更新完了", "업데이트 완료", "Mise à jour terminée", "Update abgeschlossen", "Обновление завершено"}},
    {{"安装完成", "安裝完成", "Installation complete", "インストール完了", "설치 완료", "Installation terminée", "Installation abgeschlossen", "Установка завершена"}},
    {{"安装失败，请重试。", "安裝失敗，請重試。", "Installation failed. Please try again.", "インストールに失敗しました。もう一度お試しください。", "설치에 실패했습니다. 다시 시도하세요.", "Échec de l'installation. Veuillez réessayer.", "Installation fehlgeschlagen. Bitte erneut versuchen.", "Ошибка установки. Повторите попытку."}},
    {{"正在更新，暂时无法卸载", "正在更新，暫時無法卸載", "Updating — cannot uninstall right now", "更新中のためアンインストールできません", "업데이트 중에는 제거할 수 없습니다", "Mise à jour en cours : désinstallation impossible", "Update läuft – Deinstallieren derzeit nicht möglich", "Идёт обновление — удаление сейчас недоступно"}},
    {{"正在更新，请稍候", "正在更新，請稍候", "Updating, please wait", "更新中です。しばらくお待ちください", "업데이트 중입니다. 잠시 기다려 주세요", "Mise à jour en cours, veuillez patienter", "Update läuft, bitte warten", "Обновление… Подождите"}},
    {{"正在检查更新，请稍候", "正在檢查更新，請稍候", "Checking for updates, please wait", "更新を確認中です。しばらくお待ちください", "업데이트를 확인 중입니다. 잠시 기다려 주세요", "Recherche de mises à jour, veuillez patienter", "Suche nach Updates, bitte warten", "Проверка обновлений… Подождите"}},
    {{"无法开始检查更新", "無法開始檢查更新", "Could not start update check", "更新の確認を開始できません", "업데이트 확인을 시작할 수 없습니다", "Impossible de vérifier les mises à jour", "Update-Suche konnte nicht gestartet werden", "Не удалось начать проверку обновлений"}},
    {{"无法开始更新", "無法開始更新", "Could not start update", "更新を開始できません", "업데이트를 시작할 수 없습니다", "Impossible de démarrer la mise à jour", "Update konnte nicht gestartet werden", "Не удалось начать обновление"}},
    {{"删除失败", "刪除失敗", "Delete failed", "削除に失敗しました", "삭제 실패", "Échec de la suppression", "Löschen fehlgeschlagen", "Ошибка удаления"}},
    {{"HibyOS 不能删除", "HibyOS 無法刪除", "HibyOS cannot be removed", "HibyOSは削除できません", "HibyOS는 삭제할 수 없습니다", "HibyOS ne peut pas être supprimé", "HibyOS kann nicht entfernt werden", "HibyOS нельзя удалить"}},
    {{"未安装 Compas", "未安裝 Compas", "Compas is not installed", "Compasはインストールされていません", "Compas가 설치되어 있지 않습니다", "Compas n'est pas installé", "Compas ist nicht installiert", "Compas не установлен"}},
    {{"未安装 SonixOS", "未安裝 SonixOS", "SonixOS is not installed", "SonixOSはインストールされていません", "SonixOS가 설치되어 있지 않습니다", "SonixOS n'est pas installé", "SonixOS ist nicht installiert", "SonixOS не установлен"}},
    {{"未安装 Rockbox", "未安裝 Rockbox", "Rockbox is not installed", "Rockboxはインストールされていません", "Rockbox가 설치되어 있지 않습니다", "Rockbox n'est pas installé", "Rockbox ist nicht installiert", "Rockbox не установлен"}},
    {{"未安装 GabagoolOS", "未安裝 GabagoolOS", "GabagoolOS is not installed", "GabagoolOSはインストールされていません", "GabagoolOS가 설치되어 있지 않습니다", "GabagoolOS n'est pas installé", "GabagoolOS ist nicht installiert", "GabagoolOS не установлен"}},
    {{"没有可用的 Compas 版本", "沒有可用的 Compas 版本", "No Compas release available", "利用可能なCompasがありません", "사용 가능한 Compas 버전이 없습니다", "Aucune version de Compas disponible", "Keine Compas-Version verfügbar", "Нет доступной версии Compas"}},
    {{"没有可用的 SonixOS 版本", "沒有可用的 SonixOS 版本", "No SonixOS release available", "利用可能なSonixOSがありません", "사용 가능한 SonixOS 버전이 없습니다", "Aucune version de SonixOS disponible", "Keine SonixOS-Version verfügbar", "Нет доступной версии SonixOS"}},
    {{"没有可用的 Rockbox 多启动版本", "沒有可用的 Rockbox 多重開機版本", "No multi-boot Rockbox release available", "利用可能なマルチブートRockboxがありません", "사용 가능한 멀티부트 Rockbox 버전이 없습니다", "Aucune version multi-démarrage de Rockbox disponible", "Keine Multi-Boot-Rockbox-Version verfügbar", "Нет доступной версии Rockbox для мультизагрузки"}},
    {{"没有可用的 GabagoolOS 版本", "沒有可用的 GabagoolOS 版本", "No GabagoolOS release available", "利用可能なGabagoolOSがありません", "사용 가능한 GabagoolOS 버전이 없습니다", "Aucune version de GabagoolOS disponible", "Keine GabagoolOS-Version verfügbar", "Нет доступной версии GabagoolOS"}},
    {{"没有可用的更新", "沒有可用的更新", "No update available", "利用可能な更新がありません", "사용 가능한 업데이트가 없습니다", "Aucune mise à jour disponible", "Kein Update verfügbar", "Нет доступного обновления"}},
    {{"不支持更新该系统", "不支援更新該系統", "Updating this system is not supported", "このシステムの更新には対応していません", "이 시스템의 업데이트는 지원되지 않습니다", "La mise à jour de ce système n'est pas prise en charge", "Dieses System kann nicht aktualisiert werden", "Обновление этой системы не поддерживается"}},
    {{"无法获取校验信息，请检查网络连接。", "無法取得校驗資訊，請檢查網路連線。", "Could not fetch checksum info. Check your network connection.", "チェックサム情報を取得できませんでした。ネットワーク接続を確認してください。", "체크섬 정보를 가져오지 못했습니다. 네트워크 연결을 확인하세요.", "Impossible d'obtenir les informations de somme de contrôle. Vérifiez la connexion réseau.", "Prüfsummeninformationen konnten nicht geladen werden. Prüfen Sie die Netzwerkverbindung.", "Не удалось получить контрольные суммы. Проверьте сетевое подключение."}},
    {{"校验信息不完整", "校驗資訊不完整", "Checksum info is incomplete", "チェックサム情報が不完全です", "체크섬 정보가 불완전합니다", "Les informations de somme de contrôle sont incomplètes", "Prüfsummeninformationen sind unvollständig", "Контрольные суммы неполные"}},
    {{"无法读取下载的更新包", "無法讀取下載的更新包", "Could not read the downloaded package", "ダウンロードしたパッケージを読み込めません", "다운로드한 패키지를 읽을 수 없습니다", "Impossible de lire le paquet téléchargé", "Heruntergeladenes Paket konnte nicht gelesen werden", "Не удалось прочитать загруженный пакет"}},
    {{"无法写入存储卡", "無法寫入記憶卡", "Could not write to the memory card", "メモリーカードに書き込めません", "메모리 카드에 쓸 수 없습니다", "Impossible d'écrire sur la carte mémoire", "Schreiben auf die Speicherkarte fehlgeschlagen", "Не удалось записать на карту памяти"}},
    {{"写入更新包失败", "寫入更新包失敗", "Failed to write the update package", "更新パッケージの書き込みに失敗しました", "업데이트 패키지 쓰기에 실패했습니다", "Échec de l'écriture du paquet de mise à jour", "Schreiben des Update-Pakets fehlgeschlagen", "Не удалось записать пакет обновления"}},
    {{"更新包不可读", "更新包無法讀取", "The update package is unreadable", "更新パッケージを読み込めません", "업데이트 패키지를 읽을 수 없습니다", "Le paquet de mise à jour est illisible", "Das Update-Paket ist nicht lesbar", "Пакет обновления не читается"}},
    {{"更新包大小异常", "更新包大小異常", "The update package has an unexpected size", "更新パッケージのサイズが不正です", "업데이트 패키지 크기가 올바르지 않습니다", "La taille du paquet de mise à jour est incorrecte", "Das Update-Paket hat eine unerwartete Größe", "Неожиданный размер пакета обновления"}},
    {{"不是有效的系统镜像", "不是有效的系統映像", "Not a valid system image", "有効なシステムイメージではありません", "유효한 시스템 이미지가 아닙니다", "Image système invalide", "Kein gültiges Systemabbild", "Недопустимый образ системы"}},
    {{"无法创建系统目录", "無法建立系統目錄", "Could not create the system directory", "システムディレクトリを作成できません", "시스템 디렉터리를 만들 수 없습니다", "Impossible de créer le dossier système", "Systemverzeichnis konnte nicht erstellt werden", "Не удалось создать каталог системы"}},
    {{"无法备份当前系统", "無法備份目前系統", "Could not back up the current system", "現在のシステムをバックアップできません", "현재 시스템을 백업할 수 없습니다", "Impossible de sauvegarder le système actuel", "Aktuelles System konnte nicht gesichert werden", "Не удалось сохранить резервную копию системы"}},
    {{"无法替换系统镜像", "無法替換系統映像", "Could not replace the system image", "システムイメージを置き換えできません", "시스템 이미지를 교체할 수 없습니다", "Impossible de remplacer l'image système", "Systemabbild konnte nicht ersetzt werden", "Не удалось заменить образ системы"}},
    {{"资源包格式错误", "資源包格式錯誤", "Invalid resource package format", "リソースパッケージの形式が不正です", "리소스 패키지 형식이 잘못되었습니다", "Format du paquet de ressources invalide", "Ungültiges Format des Ressourcenpakets", "Неверный формат пакета ресурсов"}},
    {{"无法准备临时目录", "無法準備暫存目錄", "Could not prepare a temporary directory", "一時ディレクトリを準備できません", "임시 디렉터리를 준비할 수 없습니다", "Impossible de préparer un dossier temporaire", "Temporäres Verzeichnis konnte nicht vorbereitet werden", "Не удалось подготовить временный каталог"}},
    {{"无法打开资源包", "無法開啟資源包", "Could not open the resource package", "リソースパッケージを開けません", "리소스 패키지를 열 수 없습니다", "Impossible d'ouvrir le paquet de ressources", "Ressourcenpaket konnte nicht geöffnet werden", "Не удалось открыть пакет ресурсов"}},
    {{"未知系统", "未知系統", "Unknown system", "不明なシステム", "알 수 없는 시스템", "Système inconnu", "Unbekanntes System", "Неизвестная система"}},
    /* ---- ADB status messages ---- */
    {{"正在开启 ADB…", "正在開啟 ADB…", "Starting ADB…", "ADB を起動中…", "ADB 시작 중…", "Démarrage d'ADB…", "ADB wird gestartet…", "Запуск ADB…"}},
    {{"正在关闭 ADB…", "正在關閉 ADB…", "Stopping ADB…", "ADB を停止中…", "ADB 중지 중…", "Arrêt d'ADB…", "ADB wird beendet…", "Остановка ADB…"}},
    {{"已开启，可通过 USB 使用 adb", "已開啟，可透過 USB 使用 adb", "Enabled — ADB is ready over USB", "有効です。USB 経由で adb を使用できます", "켜짐 — USB로 adb를 사용할 수 있습니다", "Activé — adb est disponible via USB", "Aktiviert – adb ist über USB verfügbar", "Включено — adb доступен по USB"}},
    {{"开启失败，请检查 USB 连接后重试", "開啟失敗，請檢查 USB 連線後重試", "Failed to enable. Check the USB connection and try again.", "有効化に失敗しました。USB 接続を確認して再試行してください。", "활성화 실패. USB 연결을 확인한 후 다시 시도하세요.", "Échec de l'activation. Vérifiez la connexion USB et réessayez.", "Aktivieren fehlgeschlagen. USB-Verbindung prüfen und erneut versuchen.", "Не удалось включить. Проверьте USB-подключение и повторите попытку."}},
    {{"关闭失败，请重试", "關閉失敗，請重試", "Failed to disable. Please try again.", "無効化に失敗しました。もう一度お試しください。", "비활성화 실패. 다시 시도하세요.", "Échec de la désactivation. Veuillez réessayer.", "Deaktivieren fehlgeschlagen. Bitte erneut versuchen.", "Не удалось выключить. Повторите попытку."}},
    {{"无法启动 ADB 任务", "無法啟動 ADB 工作", "Could not start the ADB task", "ADB タスクを開始できません", "ADB 작업을 시작할 수 없습니다", "Impossible de démarrer la tâche ADB", "ADB-Aufgabe konnte nicht gestartet werden", "Не удалось запустить задачу ADB"}},
    /* ---- Video OSD ---- */
    {{"查看视频信息", "查看影片資訊", "Video Info", "動画情報を表示", "동영상 정보 보기", "Infos vidéo", "Video-Info", "Информация о видео"}},
    {{"循环播放：%s", "循環播放：%s", "Loop: %s", "ループ再生：%s", "반복 재생: %s", "Lecture en boucle : %s", "Wiederholen: %s", "Повтор: %s"}},
    {{"从头播放", "從頭播放", "Play from start", "最初から再生", "처음부터 재생", "Lire depuis le début", "Von Anfang an", "С начала"}},
    {{"视频信息", "影片資訊", "Video Info", "動画情報", "동영상 정보", "Informations vidéo", "Videoinformationen", "Информация о видео"}},
    {{"文件名", "檔案名稱", "File name", "ファイル名", "파일 이름", "Nom du fichier", "Dateiname", "Имя файла"}},
    {{"大小", "大小", "Size", "サイズ", "크기", "Taille", "Größe", "Размер"}},
    {{"分辨率", "解析度", "Resolution", "解像度", "해상도", "Résolution", "Auflösung", "Разрешение"}},
    {{"循环播放", "循環播放", "Loop", "ループ再生", "반복 재생", "Lecture en boucle", "Wiederholen", "Повтор"}},
    {{"开", "開", "On", "オン", "켜짐", "Activé", "Ein", "Вкл"}},
    {{"关", "關", "Off", "オフ", "꺼짐", "Désactivé", "Aus", "Выкл"}},
    /* ---- Store update notification ---- */
    {{"已成功安装%d个应用的更新。", "已成功安裝%d個應用的更新。", "Successfully installed updates for %d apps.", "%d個のアプリの更新をインストールしました。", "%d개 앱의 업데이트를 설치했습니다.", "Mises à jour installées pour %d applications.", "Updates für %d Apps wurden installiert.", "Обновления для %d приложений установлены."}},
    {{"已更新 %s", "已更新 %s", "Updated %s", "%s を更新しました", "%s 업데이트됨", "%s mis à jour", "%s aktualisiert", "%s обновлено"}},
    /* ---- Notification demo app ---- */
    {{"通知测试", "通知測試", "Notification Test", "通知テスト", "알림 테스트", "Test de notification", "Benachrichtigungstest", "Тест уведомлений"}},
    {{"验证系统通知的横幅、通知中心与替换更新。", "驗證系統通知的橫幅、通知中心與替換更新。", "Verify banners, notification centre, and replacement updates.", "通知バナー・通知センター・更新の置き換えを確認します。", "알림 배너, 알림 센터, 교체 업데이트를 확인합니다.", "Vérifiez les bannières, le centre de notifications et les mises à jour.", "Banner, Benachrichtigungszentrum und Ersetzungs-Updates prüfen.", "Проверка баннеров, центра уведомлений и обновлений."}},
    {{"点击进入应用后会自动推送一条通知。", "點擊進入應用後會自動推送一則通知。", "Entering the app automatically pushes a notification.", "アプリを開くと通知が自動的に1件送信されます。", "앱에 들어가면 알림이 자동으로 하나 전송됩니다.", "L'ouverture de l'application envoie automatiquement une notification.", "Beim Öffnen der App wird automatisch eine Benachrichtigung gesendet.", "При входе в приложение автоматически отправляется уведомление."}},
    {{"推送通知", "推送通知", "Push Notification", "通知を送信", "알림 보내기", "Envoyer une notification", "Benachrichtigung senden", "Отправить уведомление"}},
    {{"更新同一条通知", "更新同一則通知", "Update Same Notification", "同じ通知を更新", "같은 알림 업데이트", "Mettre à jour la même notification", "Gleiche Benachrichtigung aktualisieren", "Обновить то же уведомление"}},
    {{"清除本应用通知", "清除本應用通知", "Clear This App's Notifications", "このアプリの通知をクリア", "이 앱의 알림 지우기", "Effacer les notifications de cette application", "Benachrichtigungen dieser App löschen", "Очистить уведомления приложения"}},
    {{"这是一条来自通知测试应用的通知。", "這是一則來自通知測試應用的通知。", "This is a notification from the Notification Test app.", "通知テストアプリからの通知です。", "알림 테스트 앱에서 보낸 알림입니다.", "Ceci est une notification de l'application Test de notification.", "Dies ist eine Benachrichtigung der App Benachrichtigungstest.", "Это уведомление от приложения «Тест уведомлений»."}},
    {{"通知已更新", "通知已更新", "Notification Updated", "通知を更新しました", "알림이 업데이트됨", "Notification mise à jour", "Benachrichtigung aktualisiert", "Уведомление обновлено"}},
    {{"同一条通知已被重新推送，横幅和通知中心应同步更新。", "同一則通知已被重新推送，橫幅和通知中心應同步更新。", "The same notification was pushed again; the banner and notification centre should update.", "同じ通知が再送されました。バナーと通知センターが更新されるはずです。", "같은 알림이 다시 전송되었습니다. 배너와 알림 센터가 함께 업데이트되어야 합니다.", "La même notification a été renvoyée ; la bannière et le centre de notifications doivent se mettre à jour.", "Dieselbe Benachrichtigung wurde erneut gesendet; Banner und Benachrichtigungszentrum sollten sich aktualisieren.", "То же уведомление отправлено повторно; баннер и центр уведомлений должны обновиться."}},
    {{"已推送 %d 条通知", "已推送 %d 則通知", "Posted %d notification(s)", "%d 件の通知を送信しました", "알림 %d개를 보냈습니다", "%d notification(s) envoyée(s)", "%d Benachrichtigung(en) gesendet", "Отправлено уведомлений: %d"}},
    {{"清除通知", "清除通知", "Clear notifications", "通知をクリア", "알림 지우기", "Effacer les notifications", "Benachrichtigungen löschen", "Очистить уведомления"}},
    {{"已清除通知", "已清除通知", "Notifications cleared", "通知をクリアしました", "알림을 지웠습니다", "Notifications effacées", "Benachrichtigungen gelöscht", "Уведомления очищены"}},
    {{"推送失败", "推送失敗", "Failed to post notification", "通知の送信に失敗しました", "알림 전송 실패", "Échec de l'envoi de la notification", "Benachrichtigung konnte nicht gesendet werden", "Не удалось отправить уведомление"}},
    /* ---- About / Licenses ---- */
    {{"关于", "關於", "About", "このアプリについて", "정보", "À propos", "Über", "О программе"}},
    {{"许可证", "許可證", "Licenses", "ライセンス", "라이선스", "Licences", "Lizenzen", "Лицензии"}},
    {{"开源组件、许可证与 Readme", "開源組件、許可證與 Readme", "Open-source components, licences and Readme", "オープンソースコンポーネント、ライセンス、Readme", "오픈 소스 구성 요소, 라이선스 및 Readme", "Composants open source, licences et Readme", "Open-Source-Komponenten, Lizenzen und Readme", "Компоненты с открытым кодом, лицензии и Readme"}},
    {{"ShelfOS绝非从零开始，而是站在了巨人的肩膀上。这些开源的系统或组件为ShelfOS的组成提供了巨大便利。以下是各自组件对应的许可证，ShelfOS本身基于GPL V3开源。", "ShelfOS絕非從零開始，而是站在了巨人的肩膀上。這些開源的系統或組件為ShelfOS的組成提供了巨大便利。以下是各自組件對應的許可證，ShelfOS本身基於GPL V3開源。", "ShelfOS was never built from scratch; it stands on the shoulders of giants. These open-source systems and components made ShelfOS possible. Below are the licences for each component. ShelfOS itself is released under GPL V3.", "ShelfOS はゼロから作られたものではなく、巨人の肩の上に立っています。これらのオープンソースのシステムやコンポーネントが ShelfOS の構成に大きく貢献しました。以下に各コンポーネントのライセンスを示します。ShelfOS 自体は GPL V3 で公開されています。", "ShelfOS는 처음부터 만들어진 것이 아니라 거인의 어깨 위에 서 있습니다. 이 오픈 소스 시스템과 구성 요소들이 ShelfOS를 구성하는 데 큰 도움이 되었습니다. 아래는 각 구성 요소의 라이선스이며, ShelfOS 자체는 GPL V3로 공개되어 있습니다.", "ShelfOS n'a pas été construit à partir de zéro : il repose sur les épaules de géants. Ces systèmes et composants open source ont rendu ShelfOS possible. Vous trouverez ci-dessous les licences de chaque composant. ShelfOS lui-même est publié sous GPL V3.", "ShelfOS wurde nicht von Grund auf neu entwickelt, sondern steht auf den Schultern von Giganten. Diese Open-Source-Systeme und -Komponenten haben ShelfOS ermöglicht. Unten stehen die Lizenzen der einzelnen Komponenten. ShelfOS selbst ist unter GPL V3 veröffentlicht.", "ShelfOS создан не с нуля, а стоит на плечах гигантов. Эти открытые системы и компоненты сделали ShelfOS возможным. Ниже приведены лицензии каждого компонента. Сам ShelfOS распространяется под GPL V3."}},
    {{"Copyright ©%s。基于%s开源。", "Copyright ©%s。基於%s開源。", "Copyright ©%s. Released under %s.", "Copyright ©%s。%s で公開されています。", "Copyright ©%s. %s 라이선스로 공개되었습니다.", "Copyright ©%s. Publié sous %s.", "Copyright ©%s. Veröffentlicht unter %s.", "Copyright ©%s. Распространяется под лицензией %s."}},
    {{"赞助%s", "贊助%s", "Sponsor %s", "%s をスポンサー", "%s 후원", "Soutenir %s", "%s unterstützen", "Поддержать %s"}},
    {{"请注意，此赞助和ShelfOS没有任何关系。收款码来自其原项目Github仓库的公开赞助链接，链接可能随时失效。", "請注意，此贊助和ShelfOS沒有任何關係。收款碼來自其原項目Github倉庫的公開贊助連結，連結可能隨時失效。", "Please note: this donation is not affiliated with ShelfOS in any way. The payment code comes from the public donation link in the original project's GitHub repository and may expire at any time.", "ご注意ください。この寄付は ShelfOS とは一切関係がありません。コードは元プロジェクトの GitHub リポジトリで公開されている寄付リンクに基づくもので、予告なく無効になる場合があります。", "참고: 이 후원은 ShelfOS와 전혀 관련이 없습니다. QR 코드는 원본 프로젝트의 GitHub 저장소에 공개된 후원 링크에서 제공되며 언제든 만료될 수 있습니다.", "Remarque : ce don n'a aucun lien avec ShelfOS. Le code de paiement provient du lien de don public du dépôt GitHub du projet d'origine et peut expirer à tout moment.", "Hinweis: Diese Spende steht in keiner Verbindung zu ShelfOS. Der Zahlungscode stammt aus dem öffentlich im GitHub-Repository des Originalprojekts verlinkten Spendenlink und kann jederzeit ungültig werden.", "Обратите внимание: это пожертвование никак не связано с ShelfOS. Код оплаты взят из публичной ссылки на пожертвование в GitHub-репозитории исходного проекта и может в любой момент перестать действовать."}},
    {{"扫码在手机上打开原项目 GitHub 仓库。", "掃碼在手機上開啟原項目 GitHub 倉庫。", "Scan the code on your phone to open the original project's GitHub repository.", "スマートフォンでスキャンして、元プロジェクトの GitHub リポジトリを開きます。", "휴대폰으로 스캔하여 원본 프로젝트의 GitHub 저장소를 엽니다.", "Scannez le code avec votre téléphone pour ouvrir le dépôt GitHub du projet d'origine.", "Scannen Sie den Code mit dem Smartphone, um das GitHub-Repository des Originalprojekts zu öffnen.", "Отсканируйте код на телефоне, чтобы открыть GitHub-репозиторий исходного проекта."}},
    /* ---- Lyrics keep-awake ---- */
    {{"歌词界面始终亮屏", "歌詞介面始終亮屏", "Keep screen on in lyrics view", "歌詞画面を常に点灯", "가사 화면 항상 켜기", "Garder l'écran allumé dans les paroles", "Bildschirm in Liedtextansicht eingeschaltet lassen", "Не выключать экран в режиме текста песни"}},
    {{"在歌词界面中保持屏幕常亮；手动按压电源键仍可正常熄屏。", "在歌詞介面中保持螢幕常亮；手動按壓電源鍵仍可正常熄屏。", "Keeps the screen on while lyrics are displayed; the power button can still turn the screen off manually.", "歌詞表示中は画面を点灯したままにします。電源ボタンによる手動消灯は引き続き利用できます。", "가사 화면에서 화면을 켜진 상태로 유지합니다. 전원 버튼으로 수동으로 화면을 끌 수 있습니다.", "Garde l'écran allumé pendant l'affichage des paroles ; le bouton d'alimentation peut toujours éteindre l'écran manuellement.", "Hält den Bildschirm in der Liedtextansicht eingeschaltet; die Ein-/Aus-Taste kann den Bildschirm weiterhin manuell ausschalten.", "Не выключает экран при отображении текста песни; кнопка питания по-прежнему позволяет выключить экран вручную."}},
    /* ---- Gallery viewer menu / info ---- */
    {{"查看图片信息", "查看圖片資訊", "View image info", "画像情報を表示", "이미지 정보 보기", "Voir les infos de l'image", "Bildinformationen anzeigen", "Информация об изображении"}},
    {{"设置为", "設為", "Set as", "設定先", "설정 대상", "Définir comme", "Festlegen als", "Установить как"}},
    {{"桌面壁纸", "桌面桌布", "Home wallpaper", "ホーム壁紙", "홈 배경화면", "Fond d'écran d'accueil", "Startbildschirm-Hintergrund", "Обои главного экрана"}},
    {{"锁屏壁纸", "鎖定螢幕桌布", "Lock screen wallpaper", "ロック画面の壁紙", "잠금 화면 배경화면", "Fond d'écran de verrouillage", "Sperrbildschirm-Hintergrund", "Обои экрана блокировки"}},
    {{"图片信息", "圖片資訊", "Image Info", "画像情報", "이미지 정보", "Infos de l'image", "Bildinformationen", "Информация об изображении"}},
    {{"格式", "格式", "Format", "形式", "형식", "Format", "Format", "Формат"}},
    {{"尺寸", "尺寸", "Dimensions", "サイズ", "크기", "Dimensions", "Abmessungen", "Размеры"}},
    {{"（渐进式）", "（漸進式）", " (progressive)", "（プログレッシブ）", " (프로그레시브)", " (progressif)", " (progressiv)", " (прогрессивный)"}},
    {{"解析失败", "解析失敗", "Parse failed", "解析に失敗しました", "분석 실패", "Échec de l'analyse", "Analyse fehlgeschlagen", "Ошибка разбора"}},
    {{"无法显示此图片", "無法顯示此圖片", "Unable to display this image", "この画像を表示できません", "이 이미지를 표시할 수 없습니다", "Impossible d'afficher cette image", "Dieses Bild kann nicht angezeigt werden", "Не удалось показать это изображение"}},
    {{"已设为桌面壁纸", "已設為桌面桌布", "Set as home wallpaper", "ホーム壁紙に設定しました", "홈 배경화면으로 설정됨", "Défini comme fond d'écran d'accueil", "Als Startbildschirm-Hintergrund festgelegt", "Установлено как обои главного экрана"}},
    {{"设置桌面壁纸失败", "設定桌面桌布失敗", "Failed to set home wallpaper", "ホーム壁紙の設定に失敗しました", "홈 배경화면 설정 실패", "Échec de la définition du fond d'écran d'accueil", "Startbildschirm-Hintergrund konnte nicht festgelegt werden", "Не удалось установить обои главного экрана"}},
    {{"已设为锁屏壁纸", "已設為鎖定螢幕桌布", "Set as lock screen wallpaper", "ロック画面の壁紙に設定しました", "잠금 화면 배경화면으로 설정됨", "Défini comme fond d'écran de verrouillage", "Als Sperrbildschirm-Hintergrund festgelegt", "Установлено как обои экрана блокировки"}},
    {{"设置锁屏壁纸失败", "設定鎖定螢幕桌布失敗", "Failed to set lock screen wallpaper", "ロック画面の壁紙設定に失敗しました", "잠금 화면 배경화면 설정 실패", "Échec de la définition du fond d'écran de verrouillage", "Sperrbildschirm-Hintergrund konnte nicht festgelegt werden", "Не удалось установить обои экрана блокировки"}},
    /* ---- Display double-tap wake ---- */
    {{"其他", "其他", "Other", "その他", "기타", "Autre", "Sonstiges", "Другое"}},
    {{"双击亮屏", "雙擊亮屏", "Double-tap to wake", "ダブルタップで画面点灯", "두 번 탭하여 화면 켜기", "Double tap pour allumer", "Doppeltippen zum Aufwecken", "Двойное касание для включения экрана"}},
    {{"熄屏后双击屏幕唤醒；关闭后需使用电源键唤醒。", "熄屏後雙擊螢幕喚醒；關閉後需使用電源鍵喚醒。", "Double-tap the screen to wake it; when off, use the power button to wake.", "画面消灯時に画面をダブルタップして起動できます。オフの場合は電源ボタンで起動します。", "화면이 꺼져 있을 때 화면을 두 번 탭하여 켜세요. 끄면 전원 버튼으로 켜야 합니다.", "Double-touchez l'écran pour le rallumer ; désactivé, utilisez le bouton d'alimentation.", "Zum Aufwecken doppelt auf den Bildschirm tippen; wenn aus, mit der Ein-/Aus-Taste aufwecken.", "Дважды коснитесь экрана, чтобы включить его; при отключённой функции используйте кнопку питания."}},
};

#define DICT_COUNT ((int) (sizeof(g_dict) / sizeof(g_dict[0])))
#define HT_SIZE    4096 /* Power of 2 > 2 * (DICT_COUNT + custom) */
#define MAX_EXT_ENTRIES 256

typedef struct {
    const char * key;
    const char * val;
} ht_slot_t;

static ht_slot_t g_ht[HT_SIZE];
static int g_lang_idx = L_ZH_CN;
static bool g_inited;
static char * g_ext_keys[MAX_EXT_ENTRIES];
static char * g_ext_vals[MAX_EXT_ENTRIES];
static int g_ext_count;

static uint32_t fnv1a_32(const char * s)
{
    uint32_t h = 2166136261u;
    for (const unsigned char * p = (const unsigned char *) s; *p; p++) {
        h ^= (uint32_t) *p;
        h *= 16777619u;
    }
    return h;
}

static void ht_put(const char * key, const char * val)
{
    if (!key || !key[0] || !val || !val[0]) return;
    uint32_t idx = fnv1a_32(key) & (HT_SIZE - 1u);
    for (uint32_t i = 0; i < HT_SIZE; i++) {
        uint32_t pos = (idx + i) & (HT_SIZE - 1u);
        if (!g_ht[pos].key || strcmp(g_ht[pos].key, key) == 0) {
            g_ht[pos].key = key;
            g_ht[pos].val = val;
            return;
        }
    }
}

static void free_ext_entries(void)
{
    for (int i = 0; i < g_ext_count; i++) {
        free(g_ext_keys[i]);
        free(g_ext_vals[i]);
        g_ext_keys[i] = NULL;
        g_ext_vals[i] = NULL;
    }
    g_ext_count = 0;
}

static void load_ext_lang_file(const char * code)
{
    if (!code || !code[0] || strcmp(code, "zh-CN") == 0) return;
    char rel[64], path[640];
    snprintf(rel, sizeof(rel), "/assets/lang/%s.lang", code);
    shelf_path(path, sizeof(path), rel);
    FILE * f = fopen(path, "r");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof(line), f) && g_ext_count < MAX_EXT_ENTRIES) {
        char * nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (!line[0] || line[0] == '#') continue;
        char * eq = strchr(line, '=');
        if (!eq || eq == line || !eq[1]) continue;
        *eq = '\0';
        char * k = strdup(line);
        char * v = strdup(eq + 1);
        if (k && v) {
            g_ext_keys[g_ext_count] = k;
            g_ext_vals[g_ext_count] = v;
            ht_put(k, v);
            g_ext_count++;
        } else {
            free(k);
            free(v);
        }
    }
    fclose(f);
}

static void rebuild_table(void)
{
    memset(g_ht, 0, sizeof(g_ht));
    free_ext_entries();
    if (g_lang_idx == L_ZH_CN) return;
    for (int i = 0; i < DICT_COUNT; i++) {
        const char * k = g_dict[i].s[L_ZH_CN];
        const char * v = g_dict[i].s[g_lang_idx];
        if (k && v && v[0]) ht_put(k, v);
    }
    load_ext_lang_file(g_langs[g_lang_idx].code);
}

static int find_lang_index(const char * code)
{
    if (!code || !code[0]) return L_ZH_CN;
    for (int i = 0; i < L_COUNT; i++) {
        if (strcasecmp(g_langs[i].code, code) == 0) return i;
    }
    return L_ZH_CN;
}

void shelf_i18n_init(void)
{
    if (g_inited) return;
    g_inited = true;
    g_lang_idx = find_lang_index(shelf_ui_lang());
    rebuild_table();
}

void shelf_i18n_set_lang(const char * code)
{
    g_inited = true;
    int idx = find_lang_index(code);
    shelf_ui_set_lang(g_langs[idx].code);
    if (idx != g_lang_idx) {
        g_lang_idx = idx;
        rebuild_table();
    }
}

const char * shelf_i18n_lang(void)
{
    if (!g_inited) shelf_i18n_init();
    return g_langs[g_lang_idx].code;
}

int shelf_i18n_lang_index(void)
{
    if (!g_inited) shelf_i18n_init();
    return g_lang_idx;
}

int shelf_i18n_lang_count(void)
{
    return L_COUNT;
}

const shelf_lang_info_t * shelf_i18n_lang_info(int index)
{
    if (index < 0 || index >= L_COUNT) return &g_langs[L_ZH_CN];
    return &g_langs[index];
}

const char * shelf_tr(const char * zh)
{
    if (!zh || !zh[0]) return zh ? zh : "";
    if (!g_inited) shelf_i18n_init();
    if (g_lang_idx == L_ZH_CN) return zh;

    uint32_t idx = fnv1a_32(zh) & (HT_SIZE - 1u);
    for (uint32_t i = 0; i < HT_SIZE; i++) {
        uint32_t pos = (idx + i) & (HT_SIZE - 1u);
        if (!g_ht[pos].key) return zh;
        if (strcmp(g_ht[pos].key, zh) == 0) return g_ht[pos].val;
    }
    return zh;
}

const char * shelf_i18n_app_name(const char * app_id, const char * fallback_name)
{
    if (!app_id || !app_id[0]) return shelf_tr(fallback_name);
    if (strcmp(app_id, "music") == 0)      return shelf_tr("音乐");
    if (strcmp(app_id, "photos") == 0)     return shelf_tr("图库");
    if (strcmp(app_id, "video") == 0)      return shelf_tr("视频");
    if (strcmp(app_id, "clock") == 0)      return shelf_tr("时钟");
    if (strcmp(app_id, "settings") == 0)   return shelf_tr("设置");
    if (strcmp(app_id, "files") == 0)      return shelf_tr("文件");
    if (strcmp(app_id, "calculator") == 0) return shelf_tr("计算器");
    if (strcmp(app_id, "notes") == 0)      return shelf_tr("记事");
    if (strcmp(app_id, "store") == 0)      return shelf_tr("应用市场");
    if (strcmp(app_id, "netease") == 0)    return shelf_tr("网易云音乐");
    return fallback_name ? shelf_tr(fallback_name) : app_id;
}
