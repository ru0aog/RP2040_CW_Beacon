# TODO.MD — журнал задач  
  
## Сделано  
  
- [x] Секвенсор сегментов TX (этап 2): {CAR}/{PAUSE}/{REP} — на железе,  
      автодетект по макросам, мода текста из задачи.  
      Коммиты 5c01ae3, ee67806, e75434b.  
- [x] Кириллица UTF-8 до ~500 символов: CW (CW_TAB_RU), RTTY (МТК-2),  
      JTTY (RU-атомы); буферы подняты по всей цепочке.  
- [x] Мягкая обработка битых макросов — пропуск с warning'ом, TX не роняется.  
- [x] mac_name с терминатором — {CAREFUL} не съедается как {CAR}  
      (tx_seq.cpp; template.cpp был корректен изначально).  
- [x] find_tag tmp[1101] — длинный [MSG] не обрезается на 63 символах.  
- [x] [CFG] PIN_FREQ_OUT — печать только при смене пина.  
- [x] RTC-строка: «время из паспорта» vs «дефолтная дата» по rtc_epoch_saved;  
      rtc_clear_osf — read-modify-write (EN32kHz сохраняется).  
- [x] sched_days_str — биты 1–7, дни без сдвига.  
- [x] Фильтр STATE_CHANGE во Flash-журнал (diag_flash_worthy).  
- [x] Автовосстановление time_valid в rtc_poll (RECOVERY_OK,1).  
- [x] Guard if (Serial) в diag_event.  
- [x] Буферы команд: s_line[1100], g_tx_text[1024], s_len uint16_t,  
      RSIDTX code ≤ 255.  
- [x] Watchdog-тест — пропущен по решению (USB-отключение при TX  
      не воспроизводилось после guard'ов).
- [x] PDDS clean-snap: притяжка к чистым узлам (frac=0, step=0) для CW,  
      статик-путь в полле, печать clean-node, команда PDDSNODES.  
      Коммиты de3a967, ab45318, 389524b, 614a94e.
- [x] RTTY-параметры в расписании: f[7]=скорость бод (45, 45.45, 50),  
     f[8]=разнос Гц со знаком (<0 = инверсия); динамический ModeDesc,  
     rtty_set_params/rtty_is_inverted.  
- [x] CAR на марке для RTTY (freq − base_offset_mHz); snap отключён  
     для CAR/RSID (allow_snap в vfo_prepare_grid, c_snap в ключе кэша).  
- [x] Пропуск pll-перестройки при совпадающем clk_sys — пауза между  
     сегментами секвенсора сокращена (остаток — тик seq_service).  
- [x] RSID: таблица Squares заменена на fldigi-референс — fldigi  
     декодирует маркер.  
- [x] cfg_defaults до cfg_parse_set во всех точках загрузки конфига  
     (fm_load_files, fm_update, st_config_update) — BUGS #37.  
- [x] Мода WHELL (waterfall text): 14 тонов × 50 Гц, эталонный шрифт  
     fldigi feldhell_12 (row-major), кириллица UTF-8 по Unicode CP,  
     флаги ориентации FLIP_COL/FLIP_ROW/FLIP_TONE/DIR. Проверена  
     на водопаде до 94.5 МГц.  
- [x] Мода HELL (Feld Hell): эталонный шрифт feldhell_12, 122.5 бод  
     (полупиксель 4.08 мс, 49 интервалов/символ), кириллица UTF-8.  
     Декодируется fldigi — проверено на стенде.  
- [x] PDDS: дизер отключён на чистых узлах (frac=0 → dmask=0) —  
     убрана юбка ±3 LSB на CW/HELL.  
- [x] PDDS: потолок частоты поднят 40 → 94.5 МГц (кламп в  
     pdds_calc_params_mhz и солвере).  
- [x] {CAR} в CW-задачах садится на snap'нутый чистый узел  
     (allow_snap = car_off==0); для RTTY марк остаётся точным.  

## Открытые задачи  
  
### Надёжность  
  
- [ ] **{RSID} — watchdog reset на 16-тоновой сетке.** Зависание в  
      `vfo_prepare_grid` (minimax, 32 якоря × find_nearest). `wd_report`  
      в цикле refdiv есть, но reset остаётся — проверить канал  
      WD_CH_MAIN_LOOP и зависание вне find_nearest. Диагностика:  
      printf-бисект в seg_begin (SEG_RSID). Таблица Squares/indices  
      и коды (RTTY_45=39, CW=26) — готовы, сверены с fldigi rsid_defs.cxx.  
- [ ] **RTC unavailable во время TX** — пропускать rtc_poll и рендер  
      дисплея при rt.is_transmitting (I2C-наводки от ВЧ), плюс retry  
      вместо мгновенного сброса time_valid.  
- [ ] **Задержка settling усилителя** — между AMP HIGH и vfo_key(true)  
      в st_tx_prepare нет паузы; если УМ на реле/смещении — добавить  
      delayMicroseconds()/sleep_ms().
- [ ] **Gate на ВЧ (n_arbit==0)** — на 28 МГц gate-фильтр отсекает все  
      кандидаты (clk·int < 2.41e9 при clk=389.3М, int=6 → 2.34e9);  
      fallback спасает, но арбитраж фактически отключён на 10м.  
- [ ] **RTTY-обрезка** — total=474 при буфере ~480 вместо 5790;  
      clean rebuild + проверка RTTY_MAX_SYMS.  
- [ ] **pdds-кэш сеток** — vfo_pdds_init вызывается на каждый сегмент  
      секвенсора (тройной init в логе); кэшировать по base/step/ntones.  
  
### Журнал и диагностика  
  
- [ ] **NA,NA в дате у TX_START** — log_ring_append_ev берёт живое чтение  
      RTC в момент TX; кэшировать последний валидный epoch из rtc_poll.
- [ ] **Релизная чистка PDDS** — DDS_GRID_TIMING → 0, диагностические  
      printf'ы солвера (solver v2, frac0:, clean-node:, clean-snap:)  
      под debug_flag; решить судьбу PDDSNODES в релизе.  
  
### Функционал  
  
- [ ] **{RPT=N:текст}** — повтор подстроки внутри сообщения (этап 1.5).  
- [ ] **TXNEXT** — команда: следующая задача и время старта  
      (данные из scheduler_next_due_sec).  
- [ ] **Рассинхрон CAL/XOSC_PPB** — два источника коррекции кварца;  
      решить, какой оставить, либо CAL пишет в hw_cfg.xosc_corr_ppb.  
- [ ] **Per-task [MSG_NN]** — разные тексты для разных задач  
      (сейчас один [MSG] на все).  
- [ ] **CWTX парсинг WPM** — sscanf("%u") съедает ведущую цифру текста  
      (CWTX 14097000 5NN → WPM=5, текст "NN"); проверять пробел после числа.  
- [ ] **FELD-HELL** — mode_hell, он-офф кейинг пикселей ~122.5 мс/символ,  
      шрифт 7×14; низкий приоритет (узкая ниша).  
- [ ] **Трекинг clean-узлов: качество при близком err** — солвер берёт  
     ближайший узел (int=2 на 10м), хотя в ±5 Гц есть int=6 с clk×3;  
     при err в пределах ~10-20 Гц предпочитать больший clk.  
- [ ] **RSID: 5 символов тишины перед бёрстом** — fldigi захватывает  
     надёжнее (референс thor_modem); ESCAPE-бёрст для кодов >255.  

### Заморожено (осознанные решения)  
  
- **Дизер для FSK на ВЧ** — на ≥46 МГц swing делителя (11–15 кГц) ≫ сдвига  
  170 Гц; точный сдвиг статикой недостижим, дизер размывает тоны. Принято:  
  46 МГц — потолок для RTTY на clk_gpout-архитектуре.  
- **Snap-to-clean ±20 кГц** — приоритет чистого STATIC-тона над точностью  
  узла; остаток компенсируется XOSC_PPB. Для CW приемлемо.  
- **Потолок разгона** — DDS_CAL отключён, паспорт пустой  
  (clk_sys_max=0 pll_vco_max=0); pll_sys=192 МГц фиксировано.
- **Swing ±16 кГц на 10м (PIO-DDS)** — физический предел 8-битного  
  frac-делителя при потолке pll 390 МГц (swing ≈ 2f²/(256·clk)).  
  Чистый тон на ВЧ — только snap на узел (уход в кГц) или  
  gpout-бэкенд/Si5351. Поднятие PDDS_CLK_SYS_MAX_HZ до 409 МГц  
  давало перезагрузки — не окупается (~1 кГц выигрыша). 

