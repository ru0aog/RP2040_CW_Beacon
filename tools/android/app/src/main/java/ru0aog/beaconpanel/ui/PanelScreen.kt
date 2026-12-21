package ru0aog.beaconpanel.ui  
  
import androidx.compose.foundation.background  
import androidx.compose.foundation.layout.*  
import androidx.compose.foundation.lazy.LazyColumn  
import androidx.compose.foundation.lazy.items  
import androidx.compose.foundation.lazy.rememberLazyListState  
import androidx.compose.material3.*  
import androidx.compose.runtime.*  
import androidx.compose.ui.Alignment  
import androidx.compose.ui.Modifier  
import androidx.compose.ui.graphics.Color  
import androidx.compose.ui.text.font.FontFamily  
import androidx.compose.ui.unit.dp  
import androidx.compose.ui.unit.sp  
import ru0aog.beaconpanel.proto.Protocol  
  
// Состояния маяка — как STATE_NAMES в beacon_panel.py  
val STATE_NAMES = mapOf(
    0 to "BOOT", 1 to "INIT", 2 to "IDLE", 3 to "MENU",  
    4 to "TX_PREPARE", 5 to "TX_WAIT", 6 to "TX_ACTIVE",  
    7 to "TX_ACTIVE", 8 to "TX_DONE", 9 to "ERROR"  
)  
  
private val MODES = listOf("CW", "RTTY", "RSID", "JTTY", "HELL", "WHELL")  
private val CW_WPM_PRESETS = listOf("12", "15", "18", "20", "25", "30", "35", "40")  
private val RSID_PRESETS = listOf("26", "39", "40", "41", "104")  
private val RSID_NAMES = mapOf("26" to "CW", "39" to "RTTY45", "40" to "RTTY50", "41" to "RTTY75", "104" to "FELD_HELL")  
  
data class PanelState(  
    val connected: Boolean = false,  
    val lampOn: Boolean = false,          // ON AIR  
    val statusText: String = "—",  
    val stInfo: String = "—",  
    val progValue: Int = 0,  
    val progMax: Int = 100,  
    val txEcho: String = "",  
    val log: List<String> = emptyList()  
)  
  
@OptIn(ExperimentalMaterial3Api::class)  
@Composable  
fun PanelScreen(  
    state: PanelState,  
    onSend: (String) -> Unit  
) {  
    var freq by remember { mutableStateOf("") }  
    var mode by remember { mutableStateOf("CW") }  
    var param by remember { mutableStateOf("20") }  
    var text by remember { mutableStateOf("") }  
    var modeExpanded by remember { mutableStateOf(false) }  
    var paramExpanded by remember { mutableStateOf(false) }  
  
    val paramPresets = when (mode) {  
        "CW" -> CW_WPM_PRESETS  
        "RSID" -> RSID_PRESETS  
        else -> emptyList()  
    }  
    val paramLabel = when (mode) {  
        "CW" -> "WPM"; "RTTY" -> "Бод"; "RSID" -> "код"; else -> "Парам"  
    }  
    val paramEnabled = mode in listOf("CW", "RTTY", "RSID")  
  
    Column(Modifier.fillMaxSize().padding(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {  
  
        // --- строка статуса: лампа + текст ---  
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {  
            Box(  
                Modifier  
                    .background(if (state.lampOn) Color(0xFFC00000) else Color(0xFF00AA00))  
                    .padding(horizontal = 16.dp, vertical = 6.dp)  
            ) {  
                Text(if (state.lampOn) "ON AIR" else "READY", color = Color.White, fontSize = 14.sp)  
            }  
            Column {  
                Text(state.statusText, fontSize = 14.sp)  
                Text(state.stInfo, fontSize = 12.sp, color = Color.Gray)  
            }  
            Spacer(Modifier.weight(1f))  
            Text(if (state.connected) "USB" else "—", color = if (state.connected) Color(0xFF00AA00) else Color.Gray)  
        }  
  
        // --- прогресс-бар ---  
        LinearProgressIndicator(  
            progress = { if (state.progMax > 0) state.progValue / state.progMax.toFloat() else 0f },  
            modifier = Modifier.fillMaxWidth()  
        )  
  
        // --- эхо передаваемого текста ---  
        if (state.txEcho.isNotEmpty()) {  
            Text("Передаётся: ${state.txEcho}", fontSize = 13.sp, fontFamily = FontFamily.Monospace)  
        }  
  
        // --- поля GTX ---  
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {  
            OutlinedTextField(  
                value = freq, onValueChange = { freq = it.filter(Char::isDigit) },  
                label = { Text("Частота, Гц") }, singleLine = true,  
                modifier = Modifier.weight(1f)  
            )  
            // мода  
            ExposedDropdownMenuBox(expanded = modeExpanded, onExpandedChange = { modeExpanded = it }) {  
                OutlinedTextField(  
                    value = mode, onValueChange = {}, readOnly = true,  
                    label = { Text("Мода") }, singleLine = true,  
                    modifier = Modifier.menuAnchor().width(110.dp)  
                )  
                ExposedDropdownMenu(expanded = modeExpanded, onDismissRequest = { modeExpanded = false }) {  
                    MODES.forEach { m ->  
                        DropdownMenuItem(text = { Text(m) }, onClick = {  
                            mode = m  
                            param = when (m) { "CW" -> "20"; "RSID" -> "26"; else -> "" }  
                            modeExpanded = false  
                        })  
                    }  
                }  
            }  
            // параметр  
            ExposedDropdownMenuBox(expanded = paramExpanded, onExpandedChange = { paramExpanded = it && paramPresets.isNotEmpty() }) {  
                OutlinedTextField(  
                    value = param,  
                    onValueChange = { param = it.filter(Char::isDigit) },  
                    label = { Text(paramLabel + (RSID_NAMES[param]?.let { " = $it" } ?: "")) },  
                    singleLine = true, enabled = paramEnabled,  
                    modifier = Modifier.menuAnchor().width(130.dp)  
                )  
                ExposedDropdownMenu(expanded = paramExpanded, onDismissRequest = { paramExpanded = false }) {  
                    paramPresets.forEach { p ->  
                        DropdownMenuItem(text = { Text(p) }, onClick = { param = p; paramExpanded = false })  
                    }  
                }  
            }  
        }  
  
        OutlinedTextField(  
            value = text, onValueChange = { text = it },  
            label = { Text("Текст") }, singleLine = true,  
            modifier = Modifier.fillMaxWidth()  
        )  
  
        // --- кнопки ---  
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {  
            Button(onClick = {  
                val f = freq.toLongOrNull() ?: return@Button  
                val p = if (paramEnabled) param.toIntOrNull() ?: -1 else -1  
                onSend(Protocol.buildGtx(mode, f, p, text))  
            }) { Text("Передача") }  
            OutlinedButton(onClick = { onSend(Protocol.CMD_TXSTOP) }) { Text("Стоп") }  
        }  
  
        // --- лог ---  
        val listState = rememberLazyListState()  
        LaunchedEffect(state.log.size) { if (state.log.isNotEmpty()) listState.animateScrollToItem(state.log.size - 1) }  
        LazyColumn(  
            state = listState,  
            modifier = Modifier.fillMaxWidth().weight(1f).background(Color(0xFFF5F5F5)).padding(4.dp)  
        ) {  
            items(state.log) { line ->  
                Text(line, fontSize = 11.sp, fontFamily = FontFamily.Monospace)  
            }  
        }  
    }  
}  