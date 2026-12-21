package ru0aog.beaconpanel  
  
import android.os.Bundle  
import androidx.activity.ComponentActivity  
import androidx.activity.compose.setContent  
import androidx.compose.material3.MaterialTheme  
import androidx.compose.runtime.*  
import androidx.lifecycle.lifecycleScope  
import kotlinx.coroutines.launch  
import ru0aog.beaconpanel.proto.Protocol  
import ru0aog.beaconpanel.serial.SerialWorker  
import ru0aog.beaconpanel.proto.Protocol.STATE_NAMES  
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
  
                // подписка на строки телеметрии — аналог _poll_queue в Python  
                LaunchedEffect(Unit) {  
                    worker.lines.collect { line ->  
                        ui = handleLine(ui, line)  
                    }  
                }  
                // PONG — вспышка лампы (упрощённо: просто помечаем connected)  
                LaunchedEffect(Unit) {    
                    worker.pongs.collect {    
                        // PONG — признак живого канала; вспышку можно добавить позже    
                    }    
                }    
                LaunchedEffect(Unit) {    
                    worker.link.collect { l ->    
                        ui = if (l == SerialWorker.Link.CONNECTED) {    
                            ui.copy(connected = true, statusText = "CONNECTED")    
                        } else {    
                            ui.copy(connected = false, lampOn = false,      
                                    statusText = "DISCONNECTED", stInfo = "—",      
                                    progMax = 0, progValue = 0, txEcho = "")      
                        }    
                    }    
                }    
  
                PanelScreen(state = ui, onSend = { cmd -> worker.send(cmd) })  
            }  
        }  
    }  
  
private fun handleLine(ui: PanelState, line: String): PanelState {
    // Heartbeat: служебные строки не выводим в лог
    if (line.trim() == "PONG") return ui
    if (Regex(">>\\s*PING\\s*$").containsMatchIn(line)) return ui

    val st = Protocol.parseSt(line)
        ?: return ui.copy(log = (ui.log + line).takeLast(500)) 
        return when {  
            // ключ: mode=KEY — только лампа и статус  
            st.mode == "KEY" -> if (st.state == 7) {  
                ui.copy(lampOn = true, statusText = "TX_ACTIVE mode=KEY (ключ)", stInfo = "KEY",  
                        log = (ui.log + line).takeLast(500))  
            } else {  
                ui.copy(lampOn = false, progValue = 0,  
                        statusText = "${STATE_NAMES[st.state] ?: "ST${st.state}"} mode=KEY",  
                        stInfo = STATE_NAMES[st.state] ?: "—",  
                        log = (ui.log + line).takeLast(500))  
            }  
            else -> {
                val name = STATE_NAMES[st.state] ?: "ST${st.state}"

                val newTx = st.state == 7 && !ui.lampOn

                val echoBase = if (newTx) "" else ui.txEcho

                val appendChar = st.state == 7 &&
                        st.ch != null &&
                        (newTx || st.symIdx != null &&
                                st.symIdx != ui.txLastSymIdx)

                val newEcho = if (appendChar) {
                    echoBase + st.ch
                } else {
                    echoBase
                }

                val newLastSymIdx = when {
                    st.state != 7 -> null
                    appendChar -> st.symIdx
                    newTx -> st.symIdx
                    else -> ui.txLastSymIdx
                }

                ui.copy(
                    lampOn = st.state == 7,
                    statusText = "$name mode=${st.mode} freq=${st.freq ?: "-"}",
                    stInfo = if (st.mode != null)
                        "${st.mode} ${st.freq ?: "-"} Гц"
                    else name,

                    progMax = st.symTotal ?: ui.progMax,
                    progValue = st.symIdx ?: ui.progValue,

                    txEcho = newEcho,
                    txLastSymIdx = newLastSymIdx,

                    log = (ui.log + line).takeLast(500)
                )
            }
        }  
    }  
  
    override fun onDestroy() {  
        worker.stop()  
        super.onDestroy()  
    }  
}  