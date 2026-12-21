package ru0aog.beaconpanel.proto  
  
// Парсер телеметрии [ST] и константы команд — порт из beacon_panel.py.  
// Формат: [ST] state=<n> mode=<s> freq=<hz> sym=<i>/<n> ch=U+XXXX  
//         [ST] state=<n> mode=KEY            (ключ — без freq/sym/ch)  
  
object Protocol {  
  
    const val CMD_STMON_ON  = "STMON 1"  
    const val CMD_STMON_OFF = "STMON 0"  
    const val CMD_TXSTOP    = "TXSTOP"  
    const val CMD_PING      = "PING"  
  
    const val HEARTBEAT_MS = 1000L  
    const val RECONNECT_MS = 2000L  
    const val BAUD = 115200   // CDC игнорирует, но драйвер требует значение  
  
    // Состояния маяка — зеркало beacon_state.h  
    val STATE_NAMES = mapOf(  
        0 to "BOOT", 1 to "INIT", 2 to "IDLE", 3 to "MENU",  
        4 to "SCHED", 5 to "TX_WAIT", 6 to "TX_PREPARE",  
        7 to "TX_ACTIVE", 8 to "TX_DONE", 9 to "ERROR"  
    )  
  
    val MODES = listOf("CW", "RTTY", "RSID", "JTTY", "HELL", "WHELL")  
  
    // RSID-коды реализованных мод (src/modes/rsid.h)  
    val RSID_NAMES = linkedMapOf(  
        26 to "CW", 39 to "RTTY45", 40 to "RTTY50",  
        41 to "RTTY75", 104 to "FELD_HELL"  
    )  
  
    val CW_WPM_PRESETS = listOf(12, 15, 18, 20, 25, 30, 35, 40)  
    
    // RTTY-боды — стандартные скорости; 45.45 — классический бодо    
    val RTTY_BAUD_PRESETS = listOf("45.45", "50", "75", "100", "110", "150", "300")

    // Подпись поля параметра по моде (PARAM_HINT в Python-версии)  
    val PARAM_HINT = mapOf("CW" to "WPM", "RTTY" to "бод", "RSID" to "код")  
  
    data class StReport(    
        val state: Int,    
        val mode: String?,      // null если поля нет    
        val freq: Long?,        // Гц    
        val symIdx: Int?,    
        val symTotal: Int?,    
        val ch: Char?           // символ из ch=U+XXXX, уже сконвертированный    
    )    
  
    private val ST_RE = Regex(  
        """\[ST\]\s+state=(\d+)(?:\s+mode=(\w+))?(?:\s+freq=(\d+))?(?:\s+sym=(\d+)/(\d+))?(?:\s+ch=U\+([0-9A-Fa-f]{4,6}))?"""  
    )  
  
    /** Разобрать строку телеметрии; null если не [ST]. */  
    fun parseSt(line: String): StReport? {  
        val m = ST_RE.find(line) ?: return null  
        return StReport(  
            state    = m.groupValues[1].toInt(),  
            mode     = m.groupValues[2].ifEmpty { null },  
            freq     = m.groupValues[3].toLongOrNull(),  
            symIdx   = m.groupValues[4].toIntOrNull(),  
            symTotal = m.groupValues[5].toIntOrNull(),  
            ch       = m.groupValues[6].takeIf { it.isNotEmpty() }    
                           ?.toInt(16)?.toChar()    
        )  
    }  
  
    /** Собрать команду GTX: "GTX <MODE> <freq> [param] <text>".    
     *  param — строка: WPM для CW, бод для RTTY (может быть "45.45"), код для RSID. */    
    fun buildGtx(mode: String, freqHz: Long, param: String?, text: String): String {    
        val p = if (!param.isNullOrEmpty()) " $param" else ""    
        return "GTX $mode $freqHz$p $text"    
    }  
}  