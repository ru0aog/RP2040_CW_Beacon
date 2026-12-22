# DEV.MD — RP2040_CW_Beacon: архитектура и устройство кода  
  
## Планировщик (src/scheduler.cpp)    
    
- Два режима интервалов: `interval_min` — сетка от СТАРТ (ленивый маяк),    
  `interval_sec` (Sxx в SET.TXT) — пауза от конца предыдущей TX (активный маяк).    
- Дедупликация: `s_last_fired` — поминутная для сетки, `s_last_fired_sec` —    
  посекундная для S-режима. Без посекундной S-задача блокировалась до конца минуты.    
- `s_last_tx_end_s` — секунды суток конца последней TX; обновляется только при    
  `TX_STOP_OK` (после abort пауза не стартует — осознанно).    
- Маска дней: бит `d` = день `d` (1..7), проверка `(1 << wd)` — единообразно    
  в `scheduler_check`, `scheduler_next_start_minute`, `scheduler_next_due_sec`.    
- `scheduler_next_due_sec` для S-режима считает `elapsed` как `due_now`    
  (с переходом через полночь), а не разность `due - now` — иначе раннее    
  срабатывание до полуночи.    
    
## Коррекция кварца (src/vfo/vfo_dds.cpp)    
    
- `calibrated_xosc_hz() = 12000000 + ppb*12`, ppb из `[XOSC_PPB]` в SET.TXT    
  (поле `hw_cfg.xosc_corr_ppb`, диапазон ±100000).    
- Семантика: +ppb = кварц быстрее номинала → выходная частота понижается.    
- Подобрано для текущего кварца: `+28200` ppb, остаток ~1 ppm на 145/245 МГц.    
- Паспортное `xosc_corr` (результат CAL) — отдельное поле, в расчётах не участвует.    
- Подбор: измерить частоту, `Δppb = Δf_Гц / (f_МГц · 1e-3)` с учётом знака.    
    
## Дизер и snap-to-clean (src/vfo/vfo_dds.cpp)    
    
- Осознанный приоритет: чистый STATIC-тон важнее точности узла.    
  Узлы с |err| ≤ 20 кГц побеждают дизерных кандидатов (score 0 vs 1).    
- `c_snap` для ntones>1: `ds = 256·pll_out·step_hz/f²` — в единицах Q8-делителя;    
  перевод в единицы step требует `×2^32` (исправлено, коммит 705b2b5).    
- `swing` (размах дизера) = `pll_out·256/(D·(D+1))` Гц, падает как 1/D².    
- Предел для RTTY-170: на 46 МГц (D≈16) swing≈11.2 кГц — декодируется с ошибками;    
  на 53 МГц (D≈13.5) swing≈15.3 кГц — декод не работает. Рабочая точка: ≤46 МГц.    
- Сдвиг 170 Гц формируется разностью step'ов двух тонов (Δstep/2^32 · swing) —    
  математически корректно, проблема только в размахе модуляции.    
- Minimax-поиск `pll_out` (`find_nearest` × якоря): для ntones>1 якорей    
  `2·ntones−1` — при 16 тонах (RSID) это 31 проход по ~2M итераций,    
  десятки секунд на Core 0. `wd_report` внутри `find_nearest` есть,    
  но watchdog reset на RSID-сетке наблюдался — см. «Секвенсор», ОТЛОЖЕНО.    

## PIO-DDS: clean-snap и чистые узлы (src/vfo/vfo_pdds.cpp)  
  
- Чистый узел: `f_out = clk_sys/(2·int_d)` при `frac=0, dds_step=0` —  
  статический тон без дизера. Snap применяется при `ntones==1` и  
  `err ≤ PDDS_CLEAN_SNAP_HZ` (100 Гц); для RTTY/JTTY (ntones=2) выключен —  
  разнос тонов важнее чистоты.  
- Трекинг узла в солвере идёт ДО gate-фильтра и перебирает `int_d±1` —  
  иначе на ВЧ (n_arbit==0) узел находился, но snap не применялся  
  (ранний return fallback'а обрезал snap-блок; исправлено переносом  
  snap до fallback, 614a94e).  
- Статик-путь в `vfo_pdds_poll`: при `step==0 && dmask==0` clkdiv  
  пишется один раз, аккумуляторы не копятся. Кэш `last_static_clkdiv`  
  инвалидируется по `pdds_tone_changed` — иначе после `pio_sm_init`  
  (re-init на каждый сегмент) clkdiv оставался 1.0 и частота улетала  
  (ab45318).  
- `dmask=0` при `step==0` — RPDF-шум ±3 LSB при int≥38 давал слышимый  
  хрип даже на «чистом» узле.  
- Печать `actual:` — целочисленная, `D_q32 = int<<32 | frac<<24 | step>>8`;  
  без `>>8` частота занижалась на ~0.65% (28390470 → 28390470 vs 28206000).  
- Плотность узлов ∝ int_d = clk/(2f): 80м ~190 Гц шаг (417 узлов/80 кГц),  
  10м ~13 кГц шаг (15 узлов/200 кГц, int_d≤7 под потолком 390 МГц).  
- Swing дизера ≈ `2f²/(256·clk)` — на 28 МГц ~16 кГц это физический  
  предел PIO-топологии; чистый тон только через snap на узел.  
- Команда `PDDSNODES <f1> <f2>` (src/vfo/vfo_pdds_nodes.cpp) — скан  
  pll-сетки, дедупликация по f_out (max clk), сортировка, колонка step.  
- `PDDS_SNAP_RANGE` (SET.TXT, 0..5000, дефолт 100) — поле захвата snap;  
  читается через `hw_cfg.pdds_snap_range_hz` с клампом в солвере.  
- `allow_snap` — 4-й параметр `vfo_prepare_grid` (дефолт true);  
  false для CAR/RSID-сегментов: несущая/маркер обязаны стоять на  
  расчётной частоте, snap утащил бы на узел. `c_snap` входит в ключ  
  кэша сеток — иначе CAR наследовал snap'нутый clk от TEXT-сегмента.  
- Пропуск `pdds_set_clk_sys` при `target.clk == pdds_current_clk_sys_hz`  
  — pll не перестраивается между сегментами с одинаковым clk  
  (пауза CAR→TEXT сокращена до тика секвенсора).  
- Правило: новое поле `HwConfig` = инициализация в `cfg_defaults` +  
  парсинг + строка в `fm_default_set_txt`; `cfg_defaults` обязан  
  вызываться ДО `cfg_parse_set` во всех точках (BUGS #37 — симптом  
  был «шумовой горб» в эфире, далеко от места ошибки).  
- `dmask=0` при `frac==0` (не только `step==0`): на чистом узле  
  RPDF-дизер ±3 LSB давал юбку ~±1 кГц — грязный CW/HELL.  
- Кламп цели: 94500000000 мГц (94.5 МГц) в `pdds_calc_params_mhz`  
  и солвере; ранее 40 МГц молча схлопывал любую частоту выше в 40 МГц.  
- `{CAR}` при `car_off==0` (CW/HELL/WHELL) получает `allow_snap=true` —  
  несущая и текст на одном чистом узле; для RTTY (car_off=+85 Гц)  
  snap по-прежнему выключен.  
- Полуцелые статические узлы (`frac=128`, делитель `2·pi+1`, `step=0`):  
  вдвое уплотняют сетку чистых узлов для CW при сохранении приоритета  
  `frac=0` (`cost = err + (pf ? 10 : 0)`). Период дробного делителя PIO  
  равен 2 тактам (`f_out` и `2·f_out`), программный дизер не работает.  
- Разделение трактов в `vfo_pdds_poll()` по флагу `pdds_cw_mode`:  
  - для `MODE_CW` (`pdds_cw_mode == true`): развёрнутый 64-итерационный  
    регистровый цикл в `.time_critical` с 24-битным симметричным TPDF  
    (`0x00FFFFFFu`), подавляющим рациональные биения вне чистых узлов;  
  - для всех остальных мод (`pdds_cw_mode == false`: RSID, CAR, цифровые):  
    эталонный 4-битный RPDF, сохраняющий точную позицию узких бинов FFT.  
- В `loop1()` на Core 1 во время активности VFO (`while (vfo_pdds_running())`)  
  убран выход в обвязку Arduino `main1()`, а `core_sync_core1_poll()`  
  вызывается каждые 256 итераций (~20 мкс).  

  
## RTC (src/rtc.cpp)    
    
- OSF-флаг DS3231 живёт в микросхеме (батарейка), reboot не снимает —    
  только `SETTIME` (запись времени сбрасывает OSF и ставит `time_valid`).    
- `rtc_poll` при потере связи сбрасывает `time_valid`; при возврате RTC    
  на шину время перечитывается и `time_valid` восстанавливается,    
  если дата правдоподобна и OSF/CH чист (автовосстановление применено).    
- `rtc_clear_osf()` — read-modify-write (`st & 0x7F`): снимает OSF,    
  сохраняя EN32kHz и флаги будильников (исправлено, e30f0a9).    
- Внутренний RTC (без внешней микросхемы): epoch восстанавливается    
  из паспорта (`rtc_epoch_saved`), сообщение в логе различает    
  «время из паспорта» и «дефолтная дата» (исправлено, e30f0a9).    
    
## Журнал    
    
- Каждая TX пишет 6 записей: STATE_CHANGE 38/103/120/130 + TX_START/TX_FINISH.    
  Фильтр STATE_CHANGE в `log_ring` применён — кольцо растёт медленнее.    
- `NA,NA` в дате у TX_START — RTC-чтение в момент TX неуспешно (I2C-наводки);    
  открыто: кэшировать последний валидный epoch из `rtc_poll`.    
- gui_status репортит работу ключа: [ST] state=7 mode=KEY на захват  
  тракта, state=2 mode=KEY на освобождение (по фронту  
  rt.tx_owner == TX_OWNER_KEY). Панель показывает ON AIR.  

## Секвенсор сегментов TX (src/trx/tx_seq.cpp, этап 2 шаблонизатора)    
    
- Активируется автоматически: `tx_seq_present()` ищет макросы этапа 2    
  в тексте ПОСЛЕ `tpl_expand` — ветка в `st_tx_prepare` до switch по mode_id.    
  Мода задачи (CW/RTTY/JTTY) остаётся модой текстовых сегментов; MODE_SEQ    
  в расписании не используется, param свободен.    
- Макросы (регистронезависимые):    
  - `{CAR=сек}` — несущая без модуляции, 1..60 с (прогрев УМ);    
  - `{PAUSE=сек}` — тишина, 1..600 с (`vfo_key(false)`, AMP остаётся HIGH);    
  - `{REP=N}` — повтор всей последовательности, всего N прогонов, 1..10;    
  - `{RSID}` / `{RSID=N}` — RSID-маркер (см. ОТЛОЖЕНО ниже).    
- Лимиты: `SEQ_MAX_SEG 16` сегментов, `SEQ_MAX_TEXT 1024` байт текста.    
- `mac_name` требует терминатор `=` или `}` после имени — `{CAREFUL}`    
  в тексте не съедается как `{CAR}` (исправлено, e30f0a9).    
- Битый макрос (нет аргумента, вне диапазона, нет кода RSID для моды)    
  пропускается с warning'ом `[SEQ] ... — пропущен`, TX не отменяется.    
  Фатально только: переполнение сегментов и пустая последовательность.    
- Контекст: `tx_seq_set_ctx(freq_hz, wpm, param, mode_id)` из st_tx_prepare.    
- Grid пересчитывается per-сегмент в `seg_begin()` через `vfo_prepare_grid`    
  по `desc()` под-моды; `s_seq_desc` — заглушка для штатного prepare.    
- Под-моды: `mode_by_id` для текста, `mode_rsid()` для маркера;    
  загрузчики `cw_load_message`/`rtty_load_message`/`jtty_load_message`/    
  `rsid_load_code` вызываются в `seg_begin`.    
- `{RSID}` без номера берёт код из `rsid_code_for_mode()`: RTTY→39, CW→26.    
  Для JTTY кода нет — используй `{RSID=N}`.    
- Проверено на железе (стенд без RTC, 14.15 МГц CW):    
  `{CAR=3} DE {CALL}/B {LOC} {PAUSE=5} OK{REP=2}` — несущая 3 с →    
  CW-текст → тишина 5 с → «OK» → полный повтор. Коммит e75434b.    
- ОТЛОЖЕНО: RSID-сегмент вызывает циклический watchdog reset —    
  зависание в `vfo_prepare_grid` на 16-тоновой сетке (minimax,    
  31 якорь × `find_nearest`). Таблицы `Squares`/`indices` в rsid.cpp    
  заполнены и сверены с fldigi `rsid_defs.cxx`; `base_offset_mHz`    
  переведён в `int64_t`. Сегмент пропускается — см. TODO/BUGS #13.    
- Известные мелочи: `[TPL] макрос этапа 2 проигнорирован` — штатное    
  предупреждение этапа 1 (печатается при debug_flag); `seq_encode`    
  возвращает число сегментов, не символов.    
- `{CAR}` для RTTY строится на марке: `freq − base_offset_mHz`  
  (+shift/2); для CW/JTTY — на freq. Snap для CAR/RSID отключён.  
- `tx_seq_set_ctx` расширен rtty_baud_x100/rtty_shift_hz — параметры  
  RTTY задачи применяются в seg_begin перед rtty_load_message.  
- WPM ручных посылок: CWTX/GTX пишут g_tx_wpm_override (не g_cw_wpm);  
  st_tx_prepare берёт eff_wpm = t->param ? t->param :  
  (override ? override : g_cw_wpm); сброс в st_tx_stop на всех путях  
  завершения TX (BUGS #55). CWLOOP держит override все итерации —  
  st_tx_stop между ними не вызывается.  

## Кириллица UTF-8 в сообщениях    
    
- `[MSG]` до ~500 русских символов (1024 байта UTF-8) для всех мод.    
- CW: `CW_TAB_RU` (32 буквы, Ё→Е), декодер `cw_utf8_ru` в `cw_encode`;    
  `s_chr`/`s_cur_chr` — uint16_t (индексы байт >255).    
- RTTY: МТК-2, русский регистр через код 0x00 (`MTK2_RUS`); буквы    
  Ж/Ч/Ш/Щ/Ъ/Э/Ю вне таблицы — пропускаются (нет кодов в МТК-2).    
- JTTY: RU-атомы `'XXXX` — транслитерация по 4 символа на атом;    
  EOM не реже каждых 8 атомов (`JTTY_EOM_PERIOD`).    
- Буферы: `g_tx_text[1024]`, `msg[1024]`, `s_line[1100]`,    
  `find_tag` tmp[1101], `CW_MAX_MSG 1024`/`CW_MAX_ELEMS 10240`,    
  `RTTY_MAX_SYMS 9216`, `JTTY_MAX_MSG 1024`/`JTTY_MAX_FRAMES 160`.    
- `ModeDesc.max_msg_len` — uint16_t.    
- Командный интерфейс: `s_line[1100]` + `s_len` uint16_t — длинные    
  `CWTX`/`RTTYTX` с русским текстом проходят без обрезки;    
  `RSIDTX` ограничен кодом ≤255 (e30f0a9).    
- Внимание: 500 символов ≈ CW 5+ мин, RTTY ~2 мин, JTTY ~5 мин    
  непрерывной передачи — проверять окно задачи и тепловой режим УМ.    

## RTTY-параметры задачи (src/modes/rtty.cpp)  
  
- f[7] — скорость, бод (целое или дробное: 45, 45.45, 50); 0/пропуск  
  = 45.45. Хранится как baud×100 в `TaskItem.rtty_baud_x100`;  
  `s_half_us = 50000000 / baud_x100`.  
- f[8] — разнос, Гц со знаком; <0 = инверсия mark/space; 0 = 170.  
  `s_desc` пересчитывается: step_mHz=|shift|·1000,  
  symbol_us=2·half_us, base_offset=−|shift|·500.  
- `rtty_set_params` вызывается в st_tx_prepare/seg_begin ДО чтения  
  desc и до vfo_prepare_grid; `rtty_is_inverted()` — источник истины  
  для invert в rtty_load_message.  

## Моды HELL и WHELL (src/modes/hell.cpp, whell.cpp)  
  
- Общий шрифт: эталонная таблица fldigi `feldhell_12`, row-major  
  (14 строк × 16 бит, col = бит `15 - col`), глифы 7-битные.  
  Кириллица — отдельная таблица по Unicode code point (U+0400–U+045F),  
  UTF-8 декодируется `*_utf8_next` в encode и эхе. Таблицы в каждой  
  моде свои (моды самостоятельны) — при правке править ОБЕ копии.  
- **HELL** — классический Feld Hell: OOK на одной несущей, 122.5 бод.  
  ВАЖНО: временной интервал = полупиксель 4.08 мс (`HELL_PIXEL_US 4082`),  
  символ = 49 интервалов (~400 мс), а не 98×8.16 мс — при 8163 мкс  
  fldigi рисовал двоение. Сканирование: столбцы слева направо,  
  внутри — снизу вверх (`row = 13 - ri`). На водопаде картинки нет —  
  растр рисует только декодер.  
- **WHELL** — waterfall text: каждая строка глифа = свой тон  
  (`WHELL_STEP_HZ 50`, сетка 14 тонов), столбец = время  
  (`WHELL_PIXEL_MS 50` на слот, белый = тишина полного слота).  
  Флаги ориентации: `WHELL_FLIP_COL` (зеркало глифа по горизонтали),  
  `WHELL_FLIP_ROW` (по вертикали; рабочее значение 1 — низ букв  
  в сторону большей частоты), `WHELL_FLIP_TONE` (порядок частот),  
  `WHELL_DIR` (направление обхода столбцов = наклон штрихов).  
  `WHELL_MAX_MSG` — в байтах UTF-8 (~32 русские буквы при 64).  
- Оба используют абсолютную сетку `pos = (now - s_t0)/slot` —  
  просроченные слоты пропускаются, накопления ошибки нет.  
- `s_key_state = true` в start() — учитывает поднятый вызывающим  
  ключ ({CAR}-сегмент секвенсора).  

## Телеграфный ключ (src/keyer.cpp)  
  
- Неблокирующий FSM (KS_IDLE/KS_ACQUIRE/KS_ELEMENT/KS_SPACE), шаг 1 мс.  
  Режимы KEY_MODE: 0=off 1=iambicA 2=iambicB 3=straight 4=bug  
  5=ultimatic 6=plain.  
- Педали: GPIO-прерывания защёлкивают фронты (s_*_isr_raw/t), дебаунс  
  по стабильности 3 мс в poll — короткие нажатия не теряются,  
  залипаний нет (BUGS #49, #50).  
- Фронты несущей ставит аппаратный таймер add_repeating_timer_ms(-1)  
  (key_timer_cb): vfo_key() → pio_sm_set_consecutive_pindirs —  
  ISR-безопасно. Джиттер poll-фронтов давал фазовый шум и рваные  
  края элементов (BUGS #53). В IRQ нельзя: tone/led/beacon_tx_release —  
  tx_end() отложен через s_tx_end_req → poll.  
- Переменные, читаемые из IRQ, объявлены volatile: s_st, s_phase_end,  
  s_dash, s_key_down, s_dit/dah_lvl, s_dit/dah_mem, s_squeeze_mem,  
  s_last_dash, s_wpm, s_tx_end_req.  
- Сессия TX: tx_begin() захватывает TX_OWNER_KEY, поднимает  
  rt.is_transmitting и pin_amp_act; tx_end() отпускает. Сетка VFO  
  НЕ разбирается между нажатиями — vfo_prepare_grid() вызывается  
  всегда, внутренний кэш pdds_eng_prepare_grid решает сам (наш  
  s_grid_freq — только для settle-логики).  
- s_settle_until = millis()+30 после переinit сетки — первый фронт  
  ждёт захвата PLL/clk_sys, иначе тон «садится с размаху» (BUGS #54).  
  На кэш-хите задержки нет.  
- st_idle() в loop() заглушен при rt.is_transmitting — активность  
  idle-ветки грязнила тон во время манипуляции (BUGS #52).  
- Сторож нажатия: key_wd_s (10..300 с, 0=off — парсер пока клампит  
  в 10, см. TODO); при срабатывании — tx_end + защёлка до отпускания  
  обеих педалей.  
- Чужой кадр расписания инвалидирует сетку: rt.is_transmitting &&  
  tx_owner != TX_OWNER_KEY → s_grid_freq = 0.  
- keyer_note_cw_freq() вызывается из CW-задач — KEY_FREQ=0 означает  
  «последняя CW-частота».  

## DDS-бэкенды    
    
- GPOUT (PIN_FREQ_OUT 21/23/24/25): pll_sys=192 МГц постоянно,    
  clk_gpout + дизер на Core 1.    
- PIO-DDS (иной GPIO): pll_sys автотюн под сетку, `vfo_pdds`.    
- Сообщение `[CFG] PIN_FREQ_OUT — не GPOUT-пин` печатается один раз    
  на значение пина (`s_last_pin` в config_parser.cpp).    
- `ModeDesc.base_offset_mHz` — int64_t (знаковый): RSID использует    
  −75366 мГц, беззнаковый тип заворачивал offset в ~1.8e19 (BUGS #22).


## Моды передачи (src/modes/)

Контракт мода — `mode_iface.h`: `ModeDesc` (id, ntones, step_mHz, symbol_us,
narrowband, max_msg_len, base_offset_mHz) + `Mode` (desc, encode, start,
service, abort, is_finished). Неблокирующий `service()` вызывается из
`st_tx_active()` по абсолютному расписанию `t0 + n·symbol_us`.

### Реестр и имена

- `mode_iface.h` — enum `ModeId` (16 значений: JTTY, RTTY, RSID, CW, SEQ,
  HELL, WHELL, AX25, OLIVIA, CONTESTIA, MFSK16, THOR, THOR8, DOMINOEX,
  FSQ, IFKP) + фабрики `mode_*()`.
- `mode_iface.cpp` — `mode_by_id()`: switch по всем 16 id.
- `config_parser.cpp` — `cfg_parse_tx()`: `equalsIgnoreCase` для всех 16 имён.
- `tx_seq.cpp` — `tx_seq_mode_name()`: таблица имён в порядке enum.
- `template.cpp` — `M_MODE`: таблица `mn[]` в порядке enum.
- `README.TXT` (fm_default_readme_txt) — список модов.

### Общие движки

- `mfsk_engine.h/cpp` — `mfsk_prepare()`, `mfsk_set_tone()`, `rsid_encode()`,
  таблицы `mfsk_varicode[256]`, `thor_varicode[91]`.
  **Внимание:** `domino_varicode[512][3]` и `fsq_varicode[256][2]` объявлены
  `extern` в `mfsk_engine.h`, но в `mfsk_engine.cpp` их определений нет —
  таблицы продублированы как `static const` в `dominoex.cpp`/`fsq.cpp`.
  Если на них никто не ссылается через движок — `extern`-объявления лишние;
  если ссылается — ошибка линковки. Проверить и либо убрать `extern`,
  либо добавить определения в `mfsk_engine.cpp`.

### Особенности по модам

- **AX.25** (`ax25.cpp`) — сетка 2 тона × 200 Гц готовится не через
  `vfo_prepare_grid()`, а через `ax25_prepare_frequencies()` (mark = freq−100,
  space = freq+100). В `st_tx_prepare()` и `tx_seq::seg_begin()` для
  `MODE_AX25` `vfo_prepare_grid()` не вызывается — иначе тон 0 встал бы
  на freq, а не на mark. `narrowband = false`.
- **Olivia/Contestia** (`olivia.cpp`, `contestia.cpp`) — Walsh-64/32, scramble
  `0xE257E6D0291574EC` / `0xEDB88320`, 8 тонов × 31.25 Гц, 32 мс.
  `narrowband = false` (нужен MASH).
- **MFSK16** (`mfsk16.cpp`) — FEC K=7 (0x6d/0x4f), перемежитель 4×10, Gray,
  преамбула 107 + preamble/3, START `CR STX CR`, END `CR EOT CR`, FLUSH.
  Два статических буфера (`s_tones` и `s_mfsk16_out`) — ~6 КБ RAM.
- **THOR 11/8** (`thor.cpp`) — общий энкодер `thor_encode_common()`, разница
  только в `symbol_us` (92879 / 128000) и `step_mHz` (10767 / 15625).
  IFK+ +2, преамбула 16 символов, FLUSH 4 NUL.
- **DominoEX 8** (`dominoex.cpp`) — 18 тонов × 15.625 Гц, 128 мс,
  nibble-varicode, IFK+ +2, преамбула 4×idle, START `CR STX CR`,
  END `CR EOT CR`, FLUSH 4×idle. RSID 86 (общий с THOR 8).
- **FSQ-4.5** (`fsq.cpp`) — 33 тона × 8.789 Гц, 256 мс, `fsq_varicode`,
  IFK+ +1, кадр `" \n<CALL>:текст\n "`. `narrowband = true`.
  `fsq_start()` сразу выставляет первый тон и `s_pos = 1`.
- **IFKP** (`ifkp.cpp`) — 33 тона × 11.697 Гц, 256 мс, инкрементальный сдвиг
  `(current_tone + delta) % 33`, транслитерация кириллицы в ASCII-эквиваленты.
  `narrowband = true`. RSID 1171 (второй набор — ESCAPE-бёрст).
  **Расхождение:** комментарий шапки говорит «500 мс», код — `256000` мкс.
- **RSID** (`rsid.cpp`) — 16 тонов × 10.766 Гц, 92.88 мс, RS(15,3) над GF(16).
  `encode = nullptr` — загрузка через `rsid_load_code()`. Коды > 255 —
  два бёрста (ESCAPE + код). `max_msg_len = 0`.
  **Дублирование:** таблица `RSID_SQUARES[256]` и `RSID_INDICES[12]` есть
  и в `rsid.cpp`, и в `mfsk_engine.cpp` (разные сигнатуры `rsid_encode`).
- **JTTY** (`jtty.cpp`, `jtty_codec.cpp`) — 59 тонов/кадр (13 sync + 46 data),
  32 мс, FEC K=10 tail-biting, CRC-12(0x80F), Gray. `jtty_start()` не
  вызывает `vfo_key(true)` — несущая поднимается вызывающим кодом
  (`st_tx_prepare` / `seg_advance`) до `start()`.

### Интеграция

- `st_tx_prepare()` (`RP2040_CW_Beacon.cpp`) — switch по всем 16 модам;
  для AX.25 — особая ветка сетки; `tx_seq_set_ctx()` вызывается всегда.
- `tx_seq::seg_begin()` — case для всех 12 текстовых модов; AX.25 — особая
  подготовка сетки; `SEG_RSID` реализован (вызывает `rsid_load_code()`).
- `template.cpp` — `M_MODE` использует таблицу `mn[]` (16 имён).
- `config_parser.cpp` — `cfg_parse_tx()` парсит все 16 имён; `SET.TXT`
  получил `AX25_DEST_CALL`, `AX25_DEST_SSID`, `AX25_INVERT`.
- Подрежимы многоскоростных мод в `GTX` / панели:
  - `FSQ`: `15/20/30/45/60` (FSQ-1.5 .. FSQ-6);
  - `IFKP`: `5/10/20` (IFKP 0.5 / 1.0 / 2.0, RSID 1171);
  - `THOR`: `4/5/8/11/16/22` (RSID 136/139/137/143/138/145);
  - `DOMINOEX`: `4/5/8/11/16/22` (RSID 84/85/86/87/88/90);
  - `OLIVIA` и `CONTESTIA`: `40125..321000` (4/125 .. 32/1000, полная таблица RSID);
  - `RTTY`: произвольный бод (`RTTYTX <freq> <baud*100> <±shift> <msg>`) + RSID 39/40/41.



