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
    var freq by remember { mutableStateOf("14065000") }    
    var mode by remember { mutableStateOf("CW") }    
    var param by remember { mutableStateOf("20") }    
    var text by remember { mutableStateOf("RU0AOG") }    
    var modeExpanded by remember { mutableStateOf(false) }  
    var paramExpanded by remember { mutableStateOf(false) }  
  
    val paramPresets = when (mode) {    
        "CW" -> CW_WPM_PRESETS    
        "RSID" -> RSID_PRESETS    
        "RTTY" -> Protocol.RTTY_BAUD_PRESETS    
        else -> emptyList()    
    }    
    val paramLabel = when (mode) {  
        "CW" -> "WPM"; "RTTY" -> "Бод"; "RSID" -> "код"; else -> "Парам"  
    }  
    val paramEnabled = mode in listOf("CW", "RTTY", "RSID")  
  
    Column(Modifier.fillMaxSize().padding(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {  
  
        // --- строка статуса: лампа + текст ---  
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {  
            val lampColor = when {    
                !state.connected -> Color(0xFF888888)    
                state.lampOn -> Color(0xFFC00000)    
                else -> Color(0xFF00AA00)    
            }    
            val lampText = when {    
                !state.connected -> "NO LINK"    
                state.lampOn -> "ON AIR"    
                else -> "READY"    
            }    
            Box(    
                Modifier    
                    .background(lampColor)    
                    .padding(horizontal = 16.dp, vertical = 6.dp)    
            ) {    
                Text(lampText, color = Color.White, fontSize = 14.sp)    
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
            progress = { if (state.progMax > 0) state.progValue.toFloat() / state.progMax else 0f },  
            modifier = Modifier.fillMaxWidth().height(6.dp)  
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
                modifier = Modifier.weight(2f)    
            )    
            // мода    
            ExposedDropdownMenuBox(expanded = modeExpanded, onExpandedChange = { modeExpanded = it }) {    
                OutlinedTextField(    
                    value = mode, onValueChange = {}, readOnly = true,    
                    label = { Text("Мода") }, singleLine = true,    
                    modifier = Modifier.menuAnchor().width(90.dp)    
                )    
                ExposedDropdownMenu(expanded = modeExpanded, onDismissRequest = { modeExpanded = false }) {    
                    MODES.forEach { m ->    
                        DropdownMenuItem(text = { Text(m) }, onClick = {    
                            mode = m    
                            param = when (m) { "CW" -> "20"; "RSID" -> "26"; "RTTY" -> "45.45"; else -> "" }      
                            modeExpanded = false    
                        })    
                    }    
                }    
            }    
            // параметр    
            ExposedDropdownMenuBox(expanded = paramExpanded, onExpandedChange = { paramExpanded = it && paramPresets.isNotEmpty() }) {    
                OutlinedTextField(    
                    value = param,    
                    onValueChange = { param = it.filter { c -> c.isDigit() || c == '.' } },      
                    label = { Text(paramLabel + (RSID_NAMES[param]?.let { " = $it" } ?: "")) },    
                    singleLine = true, enabled = paramEnabled,    
                    modifier = Modifier.menuAnchor().width(100.dp)    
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
                val p = if (paramEnabled) param.ifBlank { null } else null          
                if (text.isNotBlank()) onSend(Protocol.buildGtx(mode, f, p, text.trim()))        
            }) { Text("Передача") }        
            OutlinedButton(onClick = { onSend(Protocol.CMD_TXSTOP) }) { Text("Стоп") }      
        }      
      
        // --- служебные команды (порт row3 из beacon_panel.py) ---    
        Row(    
            horizontalArrangement = Arrangement.spacedBy(4.dp),    
            modifier = Modifier.fillMaxWidth()    
        ) {    
            listOf("SCHED", "STATS", "HELP").forEach { c ->    
                OutlinedButton(    
                    onClick = { onSend(c) },    
                    contentPadding = PaddingValues(horizontal = 8.dp)    
                ) { Text(c, fontSize = 11.sp) }    
            }    
            OutlinedButton(    
                onClick = { onSend("SETTIME ${System.currentTimeMillis() / 1000}") },    
                contentPadding = PaddingValues(horizontal = 8.dp)    
            ) { Text("SETTIME", fontSize = 11.sp) }    
            OutlinedButton(    
                onClick = { onSend(Protocol.CMD_STMON_ON) },    
                contentPadding = PaddingValues(horizontal = 8.dp)    
            ) { Text("STMON", fontSize = 11.sp) }    
        }    
      
        // --- командная строка ---      
        var cmd by remember { mutableStateOf("") }    
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp),    
            verticalAlignment = Alignment.CenterVertically) {    
            OutlinedTextField(    
                value = cmd, onValueChange = { cmd = it },    
                label = { Text("Команда") }, singleLine = true,    
                modifier = Modifier.weight(1f)    
            )    
            OutlinedButton(onClick = {    
                if (cmd.isNotBlank()) { onSend(cmd.trim()); cmd = "" }    
            }) { Text(">") }    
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