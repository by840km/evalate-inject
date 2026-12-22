# inject — keylogger + trojan

## keylogger/ (C++, Windows)

Поллинговый кейлоггер: `GetAsyncKeyState` + `ToUnicode` (корректные раскладки,
UTF-8), привязка к окну под фокусом, ротация лога на 256 КБ, автозапуск
через HKCU Run (`WindowsUpdate`), защита от двойного запуска.

```
build.bat          -> keylogger.exe   (MinGW g++, без консоли)
```

Лог: `%APPDATA%\Microsoft\Windows\Templates\kl_*.log`, строки вида
`[2026-12-05 14:03:11] a`, `[WINDOW] <заголовок активного окна>`.

## trojan/ (Python, stdlib only)

Обратно-соединяющийся RAT: агент (payload) + интерактивный контроллер.

- транспорт: длина-префикс, XOR-поток из PBKDF2-HMAC-SHA256 (200k итераций,
  соль соединения) + HMAC-SHA256 тег на каждый кадр
- команды: `shell`, `sysinfo`, `ping`, `download`, `upload`, `screenshot`
  (GDI → BMP), `persist on|off` (HKCU Run), `keylog start|stop|dump|clear`,
  `setc2 <host> <port>` (переподключение к новому контроллеру)
- агент: джиттер-ретраи, single-instance мутекс, `--noconsole`, иконка
  документа, имя `WindowsUpdate.exe`, значение автозапуска `SecurityHealth`

```
python controller.py --port 4444      # консоль C2
build_agent.bat                       # dist\WindowsUpdate.exe (PyInstaller)
python make_icon.py trojan.ico        # только перегенерировать иконку
```

Контроллер: `sessions` → `use <id>` → команды агента; локальные special —
`back`, `kill`, `upload <local> [remote]`, `download <remote> [local]`.

Пароль канала — `PASSPHRASE` в `proto.py` (менять в обоих клиентах один раз).
Адрес C2 агента: `RAT_HOST`/`RAT_PORT` или файл `%APPDATA%\wupd.cfg`.
