#pragma once

#include <string>
#include <windows.h>

namespace Strings {

inline bool SystemPrefersRussian() {
    LANGID lang = GetUserDefaultUILanguage();
    WORD pri = PRIMARYLANGID(lang);
    return (pri == LANG_RUSSIAN || pri == LANG_BELARUSIAN || pri == LANG_UKRAINIAN || pri == LANG_KAZAK);
}

inline bool ResolveIsRussian(const std::wstring& mode) {
    if (_wcsicmp(mode.c_str(), L"ru") == 0) return true;
    if (_wcsicmp(mode.c_str(), L"en") == 0) return false;
    return SystemPrefersRussian();
}

struct Dict {
    // Window & header
    const wchar_t* winTitle;
    const wchar_t* headerTitle;
    const wchar_t* headerSub;
    const wchar_t* btnPlay;
    const wchar_t* btnCancel;
    const wchar_t* tipBtnCancel;

    // Tabs
    const wchar_t* tabMain;
    const wchar_t* tabPatchMouse;
    const wchar_t* tabPlugins;
    const wchar_t* tabLauncher;

    // Tab 1: Main
    const wchar_t* cardDisplay;
    const wchar_t* lblResolution;
    const wchar_t* lblRefresh;
    const wchar_t* lblShadows;
    const wchar_t* lblAA;
    const wchar_t* lblScreenMode;
    const wchar_t* lblMaxFps;
    const wchar_t* lblGameLang;
    const wchar_t* gameLangDefault;
    const wchar_t* modeBorderless;
    const wchar_t* modeWindowed;
    const wchar_t* modeFullscreen;
    const wchar_t* aaOff;
    const wchar_t* aaFxaa;
    const wchar_t* aa2x2;
    const wchar_t* aa3x3;
    const wchar_t* aa4x4;
    const wchar_t* cardLaunchOpts;
    const wchar_t* chkNoMovies;
    const wchar_t* chkNoSound;
    const wchar_t* chkNoAttract;

    // Tab 2: Patch & Mouse
    const wchar_t* cardGraphics;
    const wchar_t* chkDisableVsync;
    const wchar_t* chkSmoothCam;
    const wchar_t* chkSmoothPred;
    const wchar_t* chkBgMute;
    const wchar_t* chkDxgiFlip;
    const wchar_t* chkUltraWide;
    const wchar_t* cardMouse;
    const wchar_t* chkMouseEnable;
    const wchar_t* lblMouseSpeed;
    const wchar_t* chkHwCursor;
    const wchar_t* chkRawInput;
    const wchar_t* btnAdvanced;

    // Tab 3: Plugins
    const wchar_t* pluginsEmpty;
    const wchar_t* pluginsHint;
    const wchar_t* btnPlugConfig;
    const wchar_t* btnPlugOpen;
    const wchar_t* btnPlugRefresh;
    const wchar_t* menuPlugConfig;
    const wchar_t* menuPlugNoIni;
    const wchar_t* menuPlugEnable;
    const wchar_t* menuPlugDisable;
    const wchar_t* menuPlugOpenIni;
    const wchar_t* menuPlugReveal;

    // Tab 4: Launcher
    const wchar_t* cardAppearance;
    const wchar_t* lblTheme;
    const wchar_t* themeAuto;
    const wchar_t* themeDark;
    const wchar_t* themeLight;
    const wchar_t* lblUiLang;
    const wchar_t* uiLangAuto;
    const wchar_t* uiLangRu;
    const wchar_t* uiLangEn;
    const wchar_t* btnResetDefaults;
    const wchar_t* resetConfirmTitle;
    const wchar_t* resetConfirmBody;
    const wchar_t* cardAbout;
    const wchar_t* aboutDesc;
    const wchar_t* btnOpenGameDir;
    const wchar_t* btnOpenLog;
    const wchar_t* logMissingMsg;

    // Advanced dialog
    const wchar_t* advTitle;
    const wchar_t* advCardCore;
    const wchar_t* advNoEquipCd;
    const wchar_t* advXSceneCam;
    const wchar_t* advLandmineLod;
    const wchar_t* advUnlockLangs;
    const wchar_t* advUnlockLoyalty;
    const wchar_t* advFixWinKeys;
    const wchar_t* advData2Loader;
    const wchar_t* advCardMouse;
    const wchar_t* advMfOneToOne;
    const wchar_t* advMfFixScale;
    const wchar_t* advMfSmoothCursor;
    const wchar_t* advMfMatchSens;
    const wchar_t* advMfKeepRef;
    const wchar_t* advMfFixRecenter;
    const wchar_t* advCardDebug;
    const wchar_t* advLogAll;
    const wchar_t* advDisableHwAA;

    // Errors
    const wchar_t* errLaunchTitle;
    const wchar_t* errLaunchBody;

    // Tooltips
    const wchar_t* tipShadows;
    const wchar_t* tipScreenMode;
    const wchar_t* tipMaxFps;
    const wchar_t* tipGameLang;
    const wchar_t* tipNoMovies;
    const wchar_t* tipNoSound;
    const wchar_t* tipNoAttract;
    const wchar_t* tipDisableVsync;
    const wchar_t* tipSmoothCam;
    const wchar_t* tipSmoothPred;
    const wchar_t* tipBgMute;
    const wchar_t* tipDxgiFlip;
    const wchar_t* tipUltraWide;
    const wchar_t* tipMouseEnable;
    const wchar_t* tipMouseSpeed;
    const wchar_t* tipHwCursor;
    const wchar_t* tipRawInput;
    const wchar_t* tipAdvanced;
    const wchar_t* tipNoEquipCd;
    const wchar_t* tipXSceneCam;
    const wchar_t* tipLandmineLod;
    const wchar_t* tipUnlockLangs;
    const wchar_t* tipUnlockLoyalty;
    const wchar_t* tipFixWinKeys;
    const wchar_t* tipData2Loader;
    const wchar_t* tipMfOneToOne;
    const wchar_t* tipMfFixScale;
    const wchar_t* tipMfSmoothCursor;
    const wchar_t* tipMfMatchSens;
    const wchar_t* tipMfKeepRef;
    const wchar_t* tipMfFixRecenter;
    const wchar_t* tipLogAll;
    const wchar_t* tipDisableHwAA;
};

inline const Dict& Get(bool isRu) {
    static const Dict kRu = {
        L"Worms Ultimate Mayhem — Лаунчер",
        L"Worms Ultimate Mayhem",
        L"WUM Ultimate Patch",
        L"Играть",
        L"Отмена",
        L"Закрыть лаунчер и отменить все изменения, сделанные в этом окне.",

        L"Основные",
        L"Патч и мышь",
        L"Плагины",
        L"Лаунчер",

        L"Графика и экран",
        L"Разрешение экрана",
        L"Частота обновления",
        L"Разрешение теней",
        L"Сглаживание",
        L"Режим экрана",
        L"Ограничение FPS",
        L"Язык игры",
        L"По настройкам игры",
        L"Окно без рамки",
        L"Оконный",
        L"Полный экран",
        L"Выкл (1x)",
        L"FXAA",
        L"4x (2×2 SSAA)",
        L"9x (3×3 SSAA)",
        L"16x (4×4 SSAA)",
        L"Параметры запуска",
        L"Без видеороликов",
        L"Без звука",
        L"Без демо-матча в меню",

        L"Камера, графика и звук",
        L"Отключить верт. синхронизацию (VSync)",
        L"Плавная камера и объекты (50 Гц → FPS)",
        L"Предсказание камеры 0 мс",
        L"Отключать звук в фоне",
        L"DXGI Flip-Model (Discord/OBS, добавляет задержку)",
        L"Фикс Ultra-Wide (HUD и чёрные полосы)",
        L"Мышь (WUMMouseFix)",
        L"Включить фикс мыши",
        L"Скорость:",
        L"Аппаратный курсор в меню (0 мс задержки)",
        L"Raw Input для камеры в матче",
        L"Расширенные настройки...",

        L"Нет .asi плагинов в папках plugins\\ и scripts\\",
        L"ПКМ или двойной клик — настройки плагина",
        L"Настроить",
        L"Открыть папку",
        L"Обновить",
        L"Настроить плагин…",
        L"Нет файла настроек (.ini)",
        L"Включить",
        L"Отключить",
        L"Открыть .ini в блокноте",
        L"Показать в проводнике",

        L"Оформление и интерфейс",
        L"Тема оформления",
        L"Авто (Windows)",
        L"Тёмная",
        L"Светлая",
        L"Язык лаунчера",
        L"Авто",
        L"Русский",
        L"English",
        L"Сбросить настройки по умолчанию",
        L"Сброс настроек",
        L"Сбросить все настройки патча, мыши и экрана на значения по умолчанию?",
        L"О патче",
        L"WUM Ultimate Patch - набор всевозможных исправлений для игры Worms Ultimate Mayhem, делающих старую игру значительно приятнее на современных системах. Основан на Anniversary Patch от Heatray и MouseFix от Emishka, лучший вариант для комфортной игры. Все изменения сохраняются автоматически.",
        L"Открыть папку игры",
        L"Открыть WUM.Patch.log",
        L"Файл WUM.Patch.log ещё не создан — он появится после первого запуска игры.",

        L"Расширенные настройки",
        L"WUM Patch (базовые и оконные исправления)",
        L"Убрать задержку звуков оружия (9 сек)",
        L"Фикс камеры катсцен (XSceneCamera)",
        L"Высокий LOD мин (Landmine LOD)",
        L"Разблокировать все языки в меню игры",
        L"Разблокировать бонусные предметы",
        L"Фикс клавиши Win, PrintScreen и курсора",
        L"Загрузчик модов Data2 (без CRC)",
        L"Мышь (WUMMouseFix — тонкая настройка)",
        L"Движение 1:1 (1 шаг = 1 пиксель)",
        L"Фикс сетки 640×480 и дробей (FixScale)",
        L"Плавный курсор в меню (каждый кадр)",
        L"Применять скорость в матче",
        L"Не терять позицию (KeepReference)",
        L"Фикс отскоков прицела (FixRecenter)",
        L"Отладка игры (local.cfg)",
        L"Протоколирование игры (/LOG:ALL)",
        L"Отключить аппаратное сглаживание (/DISABLEHARDWAREAA)",

        L"Ошибка запуска",
        L"Не удалось запустить WormsMayhem.exe.\nУбедитесь, что Launcher.exe находится в папке с игрой.",

        // Tooltips (RU)
        L"Разрешение карты теней. 8192 даёт максимально чёткие тени на современных видеокартах, но требует в 4 раза больше ресурсов GPU/VRAM, чем 4096. На современных системах на производительность почти не влияет.",
        L"Окно без рамки - рекомендуемый режим (быстрый Alt-Tab, поддержка Win/PrintScreen и DXGI Flip-Model). Полный экран - эксклюзивный режим /FS (отключает оконные функции).",
        L"Точный ограничитель кадров (0 = без лимита, или 15..1000). Для правильной работы G-Sync/FreeSync рекомендуется ставить на 3 FPS ниже герцовки монитора.",
        L"Принудительно задаёт язык игры при запуске. \"По настройкам игры\" оставляет язык из сохранения игры.",
        L"Пропускает вступительные заставки при запуске (/NOMOVIES).",
        L"Запускает игру полностью без звука (/NOSOUND). Без понятия кому и зачем это нужно, но пусть будет :/",
        L"Отключает автоматический запуск демонстрационного боя при долгом простое в главном меню (/NOATTRACT).",
        L"Отключает встроенную вертикальную синхронизацию игры (wglSwapIntervalEXT(0) / DXGI AllowTearing), снимая привязку FPS к герцовке. VSync добавляет задержку ввода",
        L"Плавно интерполирует камеру, 3D-объекты (червей, снаряды, ящики, тени) и анимации между 50 Гц тиками на полном FPS. Работает в мультиплеере.",
        L"Камера как в современном шутере. Применяет живые отсчёты мыши (Raw Input) к камере от 1-го и 3-го лица каждый кадр экрана, убирая любую задержку. Требует \"Плавная камера\" и \"Raw Input\".",
        L"Автоматически заглушает звук игры через FMOD при сворачивании или переключении на другое окно (не меняет микшер Windows).",
        L"Выводит OpenGL через D3D11 DXGI Flip-Model (NVIDIA Reflex + Boost). Исправляет захват \"Весь экран\" в Discord и OBS, но добавляет небольшую задержку вывода и нагрузку на GPU. Не рекомендуется к использованию. Включайте только при необходимости трансляции всего экрана. Доступно только в оконном/безрамочном режиме.",
        L"Для ультрашироких мониторов (21:9 / 32:9): исправляет пропорции HUD и убирает чёрные полосы по бокам. На 16:9 оставляйте выключенным.",
        L"Включает встроенный WUMMouseFix от Emi: устраняет ускорение, рывки, потерю дробей и задержку ввода мыши.",
        L"Множитель чувствительности мыши (0.05 - 20.00). При активном аппаратном курсоре в меню применяется в матче (если включено \"Применять скорость в матче\").",
        L"Заменяет программный курсор игры на аппаратный курсор Windows с нулевой задержкой отклика (0 мс) и точным хитбоксом в меню и арсенале. Вам это определенно понравится х)",
        L"Читает движение мыши в матче напрямую через WM_INPUT (Raw Input), минуя буферизацию DirectInput и 50 Гц ступеньки.",
        L"Открывает дополнительные технические настройки WUM Patch, тонкие параметры WUMMouseFix и флаги отладки игры.",
        L"Убирает встроенный 9-секундный таймер, из-за которого при частом переключении оружия не проигрывается звук экипировки. Теперь можно спамить звуками экипировки оружия, наслаждайтесь",
        L"Исправляет угол обзора (FOV) камер в катсценах на широкоформатных экранах (XSceneCamera).",
        L"Принудительно использует высокополигональные модели мин на любом расстоянии (Landmine LOD).",
        L"Разблокирует все 13 языков в меню настроек самой игры.",
        L"Разблокирует бонусные предметы кастомизации, привязанные к достижениям других игр Worms.",
        L"Убирает блокировку клавиш Win и PrintScreen и освобождает курсор при переключении окон (только оконный / безрамочный режим).",
        L"Отключает проверку CRC и подключает папку Data2 для модов, текстур и ресурсов WUM Patch.",
        L"Отключает дополнительное ускорение/масштабирование Windows (1 отсчёт мыши = 1 пиксель).",
        L"Устраняет привязку координат мыши к виртуальной сетке 640×480 и потерю дробных смещений.",
        L"Обновляет программный курсор меню каждый кадр. Автоматически отключается при использовании аппаратного курсора.",
        L"Применяет выбранный множитель скорости к повороту камеры и прицеливанию во время матча.",
        L"Сохраняет опорную позицию курсора при переходе между экранами, предотвращая скачки.",
        L"Убирает случайные рывки и отскоки прицела при рецентрировании мыши в матче.",
        L"Включает расширенное протоколирование самой игры в её внутренний лог (/LOG:ALL).",
        L"Отключает аппаратное сглаживание MSAA (/DISABLEHARDWAREAA). Используйте только при графических артефактах.",
    };

    static const Dict kEn = {
        L"Worms Ultimate Mayhem — Launcher",
        L"Worms Ultimate Mayhem",
        L"WUM Ultimate Patch",
        L"Play",
        L"Cancel",
        L"Close the launcher and discard all changes made during this session.",

        L"General",
        L"Patch & Mouse",
        L"Plugins",
        L"Launcher",

        L"Display & Graphics",
        L"Screen Resolution",
        L"Refresh Rate",
        L"Shadow Resolution",
        L"Anti-Aliasing",
        L"Display Mode",
        L"FPS Limit",
        L"Game Language",
        L"Use game setting",
        L"Borderless Window",
        L"Windowed",
        L"Fullscreen",
        L"Off (1x)",
        L"FXAA",
        L"4x (2×2 SSAA)",
        L"9x (3×3 SSAA)",
        L"16x (4×4 SSAA)",
        L"Launch Options",
        L"Skip intro movies",
        L"Disable sound",
        L"Disable menu demo match",

        L"Camera, Graphics & Audio",
        L"Disable built-in VSync",
        L"Smooth camera & objects (50 Hz → FPS)",
        L"Zero-latency camera prediction",
        L"Mute audio in background",
        L"DXGI Flip-Model (Discord/OBS, adds latency)",
        L"Ultra-Wide fix (HUD & letterboxing)",
        L"Mouse (WUMMouseFix)",
        L"Enable mouse fix",
        L"Speed:",
        L"Hardware menu cursor (0 ms latency)",
        L"Raw Input for in-match camera",
        L"Advanced settings...",

        L"No .asi plugins found in plugins\\ or scripts\\",
        L"Right-click or double-click to configure a plugin",
        L"Configure",
        L"Open folder",
        L"Refresh",
        L"Configure plugin…",
        L"No settings file (.ini)",
        L"Enable",
        L"Disable",
        L"Open .ini in Notepad",
        L"Show in Explorer",

        L"Appearance & Interface",
        L"Theme",
        L"Auto (Windows)",
        L"Dark",
        L"Light",
        L"Launcher Language",
        L"Auto",
        L"Русский",
        L"English",
        L"Reset settings to defaults",
        L"Reset settings",
        L"Reset all patch, mouse, and display settings to their defaults?",
        L"About",
        L"WUM Ultimate Patch - a comprehensive collection of fixes for Worms Ultimate Mayhem, making the classic game much more enjoyable on modern systems. Based on Anniversary Patch by Heatray and MouseFix by Emishka - the best way to play comfortably. All changes are saved automatically.",
        L"Open game folder",
        L"Open WUM.Patch.log",
        L"WUM.Patch.log does not exist yet — it will be created after launching the game once.",

        L"Advanced Settings",
        L"WUM Patch (core & window fixes)",
        L"Remove 9s weapon equip sound cooldown",
        L"Cutscene camera fix (XSceneCamera)",
        L"High landmine LOD (Landmine LOD)",
        L"Unlock all languages in game menu",
        L"Unlock loyalty bonus items",
        L"Fix Win key, PrintScreen & cursor release",
        L"Data2 mod loader (disable CRC)",
        L"Mouse (WUMMouseFix — fine tuning)",
        L"1:1 movement (1 count = 1 pixel)",
        L"Fix 640×480 grid & rounding (FixScale)",
        L"Smooth menu cursor (every frame)",
        L"Apply speed multiplier in match",
        L"Keep cursor reference (KeepReference)",
        L"Fix aim jumps on recenter (FixRecenter)",
        L"Game Debug (local.cfg)",
        L"Enable game logging (/LOG:ALL)",
        L"Disable hardware AA (/DISABLEHARDWAREAA)",

        L"Launch failed",
        L"Could not start WormsMayhem.exe.\nMake sure Launcher.exe is located in the game folder.",

        // Tooltips (EN)
        L"Shadow map resolution. 8192 gives razor-sharp shadows on modern GPUs, at 4x the GPU/VRAM cost of 4096. Barely affects performance on modern systems.",
        L"Borderless Window - recommended mode (fast Alt-Tab, Win/PrintScreen and DXGI Flip-Model support). Fullscreen - exclusive /FS mode (disables windowed features).",
        L"Precise QPC FPS limiter (0 = uncapped, or 15..1000). For proper G-Sync/FreeSync operation, cap 3 FPS below monitor refresh rate.",
        L"Forces the game's language on startup. \"Use game setting\" leaves the language chosen in-game untouched.",
        L"Skips intro videos on startup (/NOMOVIES).",
        L"Starts the game completely muted (/NOSOUND). No idea who needs this or why, but here it is :/",
        L"Disables the automatic attract-mode demo battle when idle in the main menu (/NOATTRACT).",
        L"Disables native OpenGL VSync (wglSwapIntervalEXT(0) / DXGI AllowTearing) so FPS is not capped to monitor refresh. VSync adds input lag.",
        L"Smoothly interpolates camera, 3D objects (worms, projectiles, crates, shadows) and animations between 50 Hz ticks at full FPS. Works in multiplayer.",
        L"Modern shooter-style camera feel. Applies live Raw Input mouse deltas to 1st- and 3rd-person camera every display frame, removing any delay. Requires \"Smooth camera\" and \"Raw Input\".",
        L"Automatically mutes game audio via FMOD when unfocused or minimized (does not touch Windows Volume Mixer).",
        L"Presents OpenGL via D3D11 DXGI Flip-Model (NVIDIA Reflex + Boost). Fixes Discord \"Entire Screen\" and OBS Display Capture, but adds slight output latency and GPU overhead. Not recommended. Enable only when needed for screen sharing. Windowed/borderless only.",
        L"For ultra-wide monitors (21:9 / 32:9): fixes HUD aspect ratio and removes side letterboxing. Keep off on 16:9.",
        L"Enables built-in WUMMouseFix by Emi: fixes mouse acceleration, stutter, rounding loss, and input lag.",
        L"Mouse speed multiplier (0.05 - 20.00). When Hardware Menu Cursor is on, applies in-match if \"Apply speed multiplier in match\" is enabled.",
        L"Replaces the game's software menu cursor with a zero-latency (0 ms) Windows hardware cursor and exact weapon-panel hitboxes. You're definitely going to like this x)",
        L"Reads in-match mouse movement directly via WM_INPUT (Raw Input), bypassing DirectInput buffering and 50 Hz quantization.",
        L"Opens additional technical WUM Patch fixes, WUMMouseFix fine-tuning options, and game debug switches.",
        L"Removes the built-in 9-second cooldown that suppresses weapon equip sounds when switching weapons rapidly. Now you can spam weapon equip sounds, enjoy!",
        L"Fixes cutscene camera aspect ratio / FOV on widescreen displays (XSceneCamera).",
        L"Forces high-detail landmine models at all distances (Landmine LOD).",
        L"Unlocks all 13 languages inside the game's own language menu.",
        L"Unlocks loyalty customization items normally gated by owning other Worms titles.",
        L"Removes DirectInput Win/PrintScreen blocks and releases cursor when switching windows (windowed/borderless only).",
        L"Disables CRC checks and mounts Data2 for custom mods, textures, and WUM Patch assets.",
        L"Disables OS scaling/acceleration (1 mouse count = 1 pixel).",
        L"Fixes virtual 640×480 coordinate snapping and fractional delta loss.",
        L"Updates the software menu cursor every frame. Automatically disabled when Hardware Menu Cursor is active.",
        L"Applies the configured mouse speed multiplier to in-match camera turning and aiming.",
        L"Preserves reference cursor position across UI transitions to avoid cursor jumps.",
        L"Prevents sudden aim jumps when the game recenters the cursor in a match.",
        L"Enables verbose internal game logging (/LOG:ALL).",
        L"Disables hardware MSAA (/DISABLEHARDWAREAA). Use only if experiencing rendering artifacts.",
    };

    return isRu ? kRu : kEn;
}

} // namespace Strings
