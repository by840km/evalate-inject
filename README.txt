Umbrella C++ — Minecraft Java 1.21.11 / Fabric

Запуск: MinecraftLauncher-combat-fix.exe; в архиве MinecraftLauncher.exe.
DLL встроена в EXE. После инъекции консоль можно закрыть: DLL остаётся в игре
до выхода из Minecraft. Повторный запуск лаунчера при живой DLL сообщает
"already injected". Для обновления перезапустите Minecraft.
По умолчанию DLL внедряется нашим manual map: не видна в списке модулей и
живёт приватным регионом в памяти. Запуск с --loader грузит DLL системным
лоадером (DLL видна как обычный модуль, без приватного региона). Смешивать
режимы нельзя: при живой DLL другого режима лаунчер просит перезапустить
Minecraft.
Правый Alt — GUI; F8 — HUD. Оформление GUI сохранено.

Изменения этой сборки:
- Инъекция по умолчанию снова manual map (приватный регион, заголовки обнулены).
  --loader — загрузка через LoadLibraryW из временной папки.
- Settings -> Main -> Safe Mode мгновенно прячет меню и HUD и приостанавливает
  Combat, не выгружая DLL. Правый Alt возвращает меню.
- DLL больше не зависит от консоли лаунчера: закрытие cmd её не выгружает
  (для загрузки лоадером выставляется событие MinecraftUI.Persist).
- TriggerBot берёт текущую цель под прицелом. Same Player удалён; сохранённое
  sticky=true из старого конфига игнорируется. Первый удар больше не ждёт таймер
  после включения. Настроенные интервалы между последующими ударами сохранены.
  Остальные фильтры (оружие, крит, щит, друзья, On Left Click) остаются настройками.
- Visuals -> HUD -> Elements -> KeyBind List показывает назначенные бинды и
  ON/OFF. Список виден и для выключенных модулей. Отдельно показывает клавишу
  KeyPearl с READY/OFF. Перетаскивается отдельно при открытой GUI.
- Combat -> KeyPearl: включите модуль и задайте Activate Key. Toggle bind включает
  модуль; Activate Key бросает жемчуг. Один бросок на новое нажатие, без повторов
  от удержания. Ищется непустой слот хотбара; при отсутствии жемчуга или кулдауне
  ничего не используется. Переключение обычное, с синхронизацией выбранного слота.
- Throw Delay и Return Delay задаются в тиках (20 тиков = 1 секунда). По умолчанию
  2 тика до броска и 2 тика до возврата; можно задать 0..20. Switch Back возвращает
  исходный слот. Ручная смена слота отменяет действие и сохраняет выбор игрока.
  GUI/экран, потеря фокуса или выключение модуля отменяют незавершённый бросок.
  Пока идёт переключение/бросок/возврат, остальные Combat-действия приостановлены.
- Исправление OpenGL pixel-unpack state для загрузки шрифтов и защита от нулевого
  viewport сохранены. Открытие настроек пишет в %TEMP%/MinecraftUI-<PID>.log.

Combat содержит TriggerBot, AimAssist, KeyPearl, InventoryTotem. Все выключены
по умолчанию. Конфиги: %LOCALAPPDATA%/MinecraftUI/configs, JSON schema 2; бинд,
настройки и позиции HUD сохраняются. Старые профили поддерживаются.

Код функций и нужных утилит перенесён в C++ из предоставленного пользователем
argon-b1.1-sources.jar. Исходный Java-мод не нужен для runtime. Связь с Minecraft —
JNI/Fabric intermediary. Raw JVM offsets не используются. Имена jvm.dll и путь
кастомной JDK не фиксированы. Работает обнаружение JVM по обычному JNI-экспорту
или наблюдению LWJGL invokePV__JJ. Действия выполняются на клиентском потоке игры.
При несовпадении версии/метода статус модуля показывает Bridge error.

Проверки:
- 89/89 JNI-сигнатур сверены с class-файлами установленной Minecraft 1.21.11.
- JVM fixture с -Xcheck:jni: первый удар с ненулевой стандартной задержкой,
  сохранение интервала между ударами, смена нескольких целей, фильтры, AimAssist,
  тотем, KeyPearl (один бросок, задержки, возврат, кулдаун, отсутствие жемчуга,
  ручная смена слота, меню, выключение), остановка runtime и освобождение JNI.
- Headless GUI: четыре страницы Combat, настройки, бинды, сохранение профиля,
  независимое перетаскивание KeyBind List, отсутствие повторов от удержания
  Activate Key, блокировка активации из открытой GUI, границы viewport.
- OpenGL fixture: настройки с русскими глифами, host PBO/unpack offsets,
  восстановление состояния; пять циклов полной загрузки/выгрузки DLL.
- Manual map fixture (лаунчер с --manual): инъекция без LoadLibraryW, заголовки
  обнулены и read-only,
  RWX отсутствует, DLL не видна в списке модулей, образ переживает закрытие
  консоли лаунчера, повторный запуск определяет уже внедрённую DLL. Прогон
  дважды: со свободными TlsSlots и с исчерпанными (как в живой игре) — тогда
  TLS-блок образа живёт в TlsExpansionSlots целевого потока.
Это проверки отдельных окружений. Новые игровые действия в живом Minecraft
отдельно ещё не проверены. Причина предыдущего вылета не подтверждена dump-файлом.

Доделано (usermode, собирается):
- XorPack (source/src/xor_pack.*): симметричный XOR, период 1/2/3/key.len,
  свежий ключ на каждый запуск (RtlGenRandom). Это ОБФУСКАЦИЯ, не криптография:
  расшифрованные байты лежат в памяти открыто, сканер памяти их видит.
- Stealth (source/src/stealth.*): обнуление страницы PE-заголовков + readonly,
  анлинк PEB-списков (InLoadOrder/InMemoryOrder/InInitializationOrder).
  Manual map и так не добавляет модуль. Не делает регион невидимым.
- ManualMap::InjectEx + ManualMap::Options (wipeHeaders, unlinkPeb).
- PayloadFetch (source/src/payload_fetch.*): WinHTTP забор DLL с бэкенда в
  память, НИЧЕГО не пишется на диск; per-run токен X-Payload-Token + ?nonce=;
  опционально X-Xor-Key-Hex / X-Xor-Period от сервера; свежий токен каждый
  запуск. Нужен HTTPS на бэкенде; XOR транспорта не заменяет TLS.
- Флаги лаунчера: --stealth; --backend <url> [--backend-token <t>];
  --payload <file.dll> (читать в память, не переписывать); существующие
  --manual/--loader/--pid. Встроенная DLL и --loader остаются как fallback.
- Референс-бэкенд: backend/server.py (держит client.dll, отдаёт свежий per-run
  XOR-ключ + period, проверяет токен). На VDS запускать за TLS.
- Kernel-mode: kernel/MmStealth.c + kernel/MmStealthIoctl.h + kernel/README.md.
  МИНИМАЛЬНЫЙ WDM-каркас, НЕ скомпилирован и НЕ загружен (нет WDK km + подписи
  драйвера здесь). НЕ реализует полный kernel manual map. Честно: полное
  скрытие региона от сканера требует kernel VAD unlink (недокументировано,
  зависит от версии Windows, триггерит PatchGuard) и не гарантируется;
  ограничивают VBS/HVCI/kCFG. Референсы на внешние проекты: Nidhogg
  (kernel injection, скрытие модулей/потоков/процессов, обход memory scanner,
  PatchGuard-оговорки) и kdmapper (kernel manual map самого драйвера). XOR не
  равно скрытию от памяти.
  Сборка драйвера: VS2022 + WDK, testsigning, VM. Не на production.

Сборка (Visual Studio 2022 C++ x64 и CMake):
cmake -S source -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --target MinecraftLauncher
Результат: build/Release/MinecraftLauncher.exe со встроенной DLL.
MCUI_TEST_API по умолчанию OFF; поставляемый EXE собран с OFF.

Тесты:
source/tests/jni/run-tests.ps1 -JavaHome <JDK 21+>
source/tests/unload/run-tests.ps1 -DllPath <MinecraftUI.dll>
source/tests/settings/run-tests.ps1
GUI fixture: cmake -S source/tests/gui -B gui-build, затем build и запуск DragCheck.
settings тест собирает отдельную DLL с MCUI_TEST_API=ON.

Источник переноса и лицензии: source/third_party/argon/NOTICE.txt и LGPL-3.0.txt.
Остальные лицензии сохранены рядом с JNI headers, ImGui, MinHook и JSON.
