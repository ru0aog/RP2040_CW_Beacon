package ru0aog.beaconpanel

import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.*
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import ru0aog.beaconpanel.proto.Protocol
import ru0aog.beaconpanel.proto.Protocol.STATE_NAMES
import ru0aog.beaconpanel.serial.SerialWorker
import ru0aog.beaconpanel.ui.PanelScreen
import ru0aog.beaconpanel.ui.PanelState

class MainActivity : ComponentActivity() {

    private lateinit var worker: SerialWorker

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        worker = SerialWorker(this)
        worker.start()

        setContent {
            MaterialTheme {
                var ui by remember { mutableStateOf(PanelState()) }
                val scope = rememberCoroutineScope()

                // Буферы приёма многострочных ответов с маяка
                var readingTx by remember { mutableStateOf(false) }
                val txBuf = remember { mutableStateListOf<String>() }

                var readingSet by remember { mutableStateOf(false) }
                val setBuf = remember { mutableStateListOf<String>() }
                var pendingKeyFreq by remember { mutableStateOf<String?>(null) }

                var readingSched by remember { mutableStateOf(false) }
                val schedBuf = remember { mutableStateListOf<String>() }

                var readingStats by remember { mutableStateOf(false) }
                val statsBuf = remember { mutableStateListOf<String>() }

                LaunchedEffect(Unit) {
                    worker.lines.collect { line ->
                        val trimmed = line.trim()
                        if (trimmed == "PONG") return@collect
                        if (Regex(">>\\s*PING\\s*$").containsMatchIn(line)) return@collect

                        // 1. Поток чтения TX.TXT (GTXREAD)
                        if ("<<TX_BEGIN>>" in trimmed) {
                            readingTx = true
                            txBuf.clear()
                            return@collect
                        }
                        if ("<<TX_END>>" in trimmed && readingTx) {
                            readingTx = false
                            val parsed = Protocol.parseTxTxt(txBuf.toList())
                            ui = ui.copy(txData = parsed, bannerMsg = "TX.TXT загружен (${parsed.tasks.size} задач)")
                            return@collect
                        }
                        if (readingTx) {
                            txBuf.add(line)
                            return@collect
                        }

                        // 2. Поток чтения SET.TXT (GSETREAD)
                        if ("<<SET_BEGIN>>" in trimmed) {
                            readingSet = true
                            setBuf.clear()
                            return@collect
                        }
                        if ("<<SET_END>>" in trimmed && readingSet) {
                            readingSet = false
                            val parsed = Protocol.parseSetTxt(setBuf.toList())
                            val kf = pendingKeyFreq
                            if (kf != null) {
                                pendingKeyFreq = null
                                val updVals = parsed.values.toMutableMap()
                                updVals["KEY_FREQ"] = kf
                                val updatedSet = parsed.copy(values = updVals)
                                ui = ui.copy(setData = updatedSet, bannerMsg = "[KEY_FREQ]=$kf Гц записан")
                                worker.sendLines(Protocol.buildSetWriteCommands(updatedSet))
                            } else {
                                ui = ui.copy(setData = parsed, bannerMsg = "SET.TXT загружен")
                            }
                            return@collect
                        }
                        if (readingSet) {
                            setBuf.add(line)
                            return@collect
                        }

                        // 3. Таблица SCHED
                        if (trimmed.startsWith("+-----+------+")) {
                            if (!readingSched) {
                                readingSched = true
                                schedBuf.clear()
                            }
                            schedBuf.add(line)
                            return@collect
                        }
                        if (readingSched) {
                            schedBuf.add(line)
                            if (trimmed.startsWith("след. старт")) {
                                readingSched = false
                                ui = ui.copy(schedLines = schedBuf.toList())
                            }
                            return@collect
                        }

                        // 4. Экран состояния STATS
                        if (trimmed.startsWith("===")) {
                            if (!readingStats) {
                                readingStats = true
                                statsBuf.clear()
                                statsBuf.add(line)
                                return@collect
                            } else {
                                statsBuf.add(line)
                                readingStats = false
                                ui = ui.copy(statsLines = statsBuf.toList())
                                return@collect
                            }
                        }
                        if (readingStats) {
                            statsBuf.add(line)
                            return@collect
                        }

                        // 5. Обычная телеметрия [ST] и одиночные ответы
                        val prevState = ui.rawState
                        val prevPending = ui.pendingCmd
                        val prevLoopCmd = ui.loopCmd
                        val wasTx = ui.lampOn

                        val nextUi = handleLine(ui, line)
                        ui = nextUi

                        // После окончания RSID запускаем основную моду через 1000 мс
                        if (prevPending != null && nextUi.rawState == 2 && nextUi.rsidSeenTx) {
                            val cmd = prevPending
                            ui = ui.copy(pendingCmd = null, rsidSeenTx = false)
                            scope.launch {
                                delay(1000L)
                                if (ui.connected) worker.send(cmd)
                            }
                        } else if (ui.txLoopOn && prevLoopCmd != null && nextUi.rawState == 2 && (wasTx || prevState in listOf(6, 7, 8))) {
                            val cmd = prevLoopCmd
                            scope.launch {
                                delay(1000L)
                                if (ui.connected && ui.txLoopOn) worker.send(cmd)
                            }
                        }
                    }
                }

                LaunchedEffect(ui.connected, ui.lampOn, ui.rawState) {
                    while (ui.connected) {
                        val isBusyTx = ui.lampOn || ui.rawState in listOf(6, 7, 8)
                        if (!isBusyTx) {
                            worker.send("TIME")
                        }
                        delay(1000L)
                    }
                }

                LaunchedEffect(Unit) {
                    worker.link.collect { l ->
                        if (l == SerialWorker.Link.CONNECTED) {
                            ui = ui.copy(connected = true, statusText = "CONNECTED", bannerMsg = "Маяк подключён")
                            worker.send("GREV")
                            worker.send("GFREQ")
                            worker.send("TIME")
                            delay(250)
                            worker.send("GTXREAD")
                            delay(250)
                            worker.send("GSETREAD")
                        } else {
                            readingTx = false
                            readingSet = false
                            readingSched = false
                            readingStats = false
                            ui = ui.copy(
                                connected = false, lampOn = false, rawState = null,
                                statusText = "DISCONNECTED", stInfo = "—",
                                progMax = 0, progValue = 0, txEcho = "",
                                pendingCmd = null, rsidSeenTx = false, txLoopOn = false,
                                bannerMsg = "Ожидание подключения USB OTG..."
                            )
                        }
                    }
                }

                PanelScreen(
                    state = ui,
                    onSend = { cmd -> worker.send(cmd) },
                    onUploadPic = { slot, bytes, onProg ->
                        worker.uploadPicSectors(slot, bytes, onProg)
                    },
                    onDownloadPic = { slot, onProg ->
                        worker.downloadPicFromBeacon(slot, onProg)
                    },
                    onStartTx = { rsidCmd, mainCmd, isLoop ->
                        ui = ui.copy(
                            txLoopOn = isLoop,
                            loopCmd = if (isLoop) mainCmd else null,
                            pendingCmd = if (rsidCmd != null) mainCmd else null,
                            rsidSeenTx = false
                        )
                        if (rsidCmd != null) {
                            worker.send(rsidCmd)
                        } else {
                            worker.send(mainCmd)
                        }
                    },
                    onStopTx = {
                        ui = ui.copy(
                            pendingCmd = null,
                            rsidSeenTx = false,
                            txLoopOn = false,
                            loopCmd = null
                        )
                        worker.send(Protocol.CMD_TXSTOP)
                    },
                    onToggleRev = {
                        worker.send(if (ui.revOn) "GREV 0" else "GREV 1")
                    },
                    onSetKeyFreq = { freqStr ->
                        val f = freqStr.toLongOrNull()
                        if (f != null && f in 8000L..256000000L && ui.connected) {
                            pendingKeyFreq = freqStr
                            worker.send("GSETREAD")
                        }
                    },
                    onTxDataChange = { updated -> ui = ui.copy(txData = updated) },
                    onWriteTx = { data ->
                        worker.sendLines(Protocol.buildTxWriteCommands(data))
                        ui = ui.copy(bannerMsg = "Запись TX.TXT на маяк...")
                        scope.launch {
                            delay(1300L)
                            worker.send("SCHED")
                            delay(300L)
                            worker.send("GTXREAD")
                        }
                    },
                    onSetDataChange = { updated -> ui = ui.copy(setData = updated) },
                    onWriteSet = { data ->
                        worker.sendLines(Protocol.buildSetWriteCommands(data))
                        ui = ui.copy(bannerMsg = "Запись SET.TXT на маяк...")
                        scope.launch {
                            delay(1600L)
                            worker.send("GSETREAD")
                        }
                    }
                )
            }
        }
    }

    private fun handleLine(ui: PanelState, line: String): PanelState {
        val trimmed = line.trim()
        if (trimmed == "GREV=1" || trimmed == "GREV=0") {
            return ui.copy(revOn = trimmed.endsWith("1"))
        }
        val mFreq = Regex("^GFREQ=(\\d+)$").find(trimmed)
        if (mFreq != null) {
            return ui.copy(beaconFreq = mFreq.groupValues[1])
        }
        val mTime = Regex("""(\d{4}-\d{2}-\d{2}\s+\d{2}:\d{2}:\d{2})""").find(trimmed)
        if (mTime != null && !trimmed.startsWith("[")) {
            return ui.copy(rtcTime = "${mTime.groupValues[1]} UTC")
        }
        if (trimmed.startsWith("OK:") || trimmed.startsWith("TX:") || trimmed.startsWith("GTX:") || trimmed.startsWith("GSET:")) {
            return ui.copy(bannerMsg = trimmed)
        }
        if (trimmed.startsWith("[SCAN]") || trimmed.startsWith("[INIT]")) {
            return ui.copy(
                bannerMsg = trimmed,
                statsLines = (ui.statsLines + trimmed).takeLast(40)
            )
        }

        val st = Protocol.parseSt(line) ?: return ui

        if (st.mode == "KEY") {
            return if (st.state == 7) {
                ui.copy(rawState = 7, lampOn = true, statusText = "TX_ACTIVE mode=KEY", stInfo = "KEY")
            } else {
                ui.copy(
                    rawState = st.state, lampOn = false, progValue = 0,
                    statusText = "${STATE_NAMES[st.state] ?: "ST${st.state}"} mode=KEY",
                    stInfo = STATE_NAMES[st.state] ?: "—"
                )
            }
        }

        if (st.waitStr != null) {
            return ui.copy(
                rawState = 6, lampOn = false, progValue = 0,
                statusText = "WAIT_SLOT mode=${st.mode} до старта ${st.waitStr}",
                stInfo = "${st.mode} ${st.freq ?: "-"} Гц (${st.waitStr})"
            )
        }

        val name = STATE_NAMES[st.state] ?: "ST${st.state}"
        val newTx = st.state == 2 || st.state == 6 || (st.state == 7 && !ui.lampOn)
        val echoBase = if (newTx) "" else ui.txEcho
        val appendChar = st.state == 7 && st.ch != null && (newTx || (st.symIdx != null && st.symIdx != ui.txLastSymIdx))
        val newEcho = if (appendChar) echoBase + st.ch else echoBase
        val newLastSymIdx = when {
            st.state != 7 -> null
            appendChar -> st.symIdx
            newTx -> st.symIdx
            else -> ui.txLastSymIdx
        }
        val seenRsid = ui.rsidSeenTx || (ui.pendingCmd != null && st.mode == "RSID" && st.state in listOf(6, 7, 8))

        return ui.copy(
            rawState = st.state,
            lampOn = st.state == 7,
            rsidSeenTx = seenRsid,
            statusText = "$name mode=${st.mode ?: "-"} freq=${st.freq ?: "-"}",
            stInfo = if (st.mode != null) "${st.mode} ${st.freq ?: "-"} Гц" else name,
            progMax = st.symTotal ?: ui.progMax,
            progValue = if (st.state == 7) (st.symIdx ?: ui.progValue) else 0,
            txEcho = newEcho,
            txLastSymIdx = newLastSymIdx
        )
    }

    override fun onDestroy() {
        worker.stop()
        super.onDestroy()
    }
}

