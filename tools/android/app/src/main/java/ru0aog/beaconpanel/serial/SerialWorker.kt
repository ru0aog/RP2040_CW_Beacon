package ru0aog.beaconpanel.serial  
  
import android.content.Context  
import android.hardware.usb.UsbDevice  
import android.hardware.usb.UsbManager  
import android.util.Log  
import com.hoho.android.usbserial.driver.UsbSerialPort  
import com.hoho.android.usbserial.driver.UsbSerialProber  
import com.hoho.android.usbserial.util.SerialInputOutputManager  
import kotlinx.coroutines.*  
import kotlinx.coroutines.flow.MutableSharedFlow  
import kotlinx.coroutines.flow.MutableStateFlow  
import ru0aog.beaconpanel.proto.Protocol  
import java.util.concurrent.Executors
import java.io.ByteArrayOutputStream
  
// Порт SerialWorker из beacon_panel.py:  
// connect -> STMON 1 -> read loop -> heartbeat PING 1с -> reconnect 2с.  
// События наружу — через StateFlow/SharedFlow (аналог queue в Python).  
  
class SerialWorker(private val context: Context) {  
  
    enum class Link { DISCONNECTED, CONNECTING, CONNECTED }  
  
    // Состояние соединения для UI  
    val link = MutableStateFlow(Link.DISCONNECTED)  
    // Имя подключённого устройства (для статус-строки)  
    val portName = MutableStateFlow("")  
    // Входящие строки (уже разбитые по \n, без \r)  
    val lines = MutableSharedFlow<String>(extraBufferCapacity = 256)  
    // PONG — для вспышки лампы  
    val pongs = MutableSharedFlow<Unit>(extraBufferCapacity = 8)  
  
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)  
    private var port: UsbSerialPort? = null  
    private var ioManager: SerialInputOutputManager? = null  
    private var readJob: Job? = null  
    private var heartbeatJob: Job? = null  
    private var reconnectJob: Job? = null  
    @Volatile private var running = false  
    @Volatile private var wantStop = false  
  
    private val usbManager get() =  
        context.getSystemService(Context.USB_SERVICE) as UsbManager  
  
    // ---- публичное API ----  
  
    fun start() {  
        if (running) return  
        running = true  
        wantStop = false  
        reconnectJob = scope.launch { connectLoop() }  
    }  
  
    fun stop() {  
        wantStop = true  
        running = false  
        reconnectJob?.cancel()  
        heartbeatJob?.cancel()  
        readJob?.cancel()  
        closePort()  
        link.value = Link.DISCONNECTED  
    }  
  
    /** Отправить команду (добавляет \n). Потокобезопасно. */  
    fun send(cmd: String) {      
        val p = port ?: return      
        if (cmd != Protocol.CMD_PING) lines.tryEmit("> $cmd")      
        scope.launch {    
            try {    
                p.write((cmd + "\n").toByteArray(Charsets.US_ASCII), 1000)    
            } catch (e: Exception) {    
                Log.w(TAG, "write failed: ${e.message}")    
            }    
        }    
    }    
  
    // ---- внутреннее ----  
  
    private suspend fun connectLoop() {  
        while (running && !wantStop) {  
            if (link.value == Link.CONNECTED) { delay(200); continue }  
            link.value = Link.CONNECTING  
            val dev = findDevice()  
            if (dev == null) { delay(Protocol.RECONNECT_MS); continue }  
            if (!ensurePermission(dev)) { delay(Protocol.RECONNECT_MS); continue }  
            if (openPort(dev)) {  
                link.value = Link.CONNECTED  
                portName.value = dev.deviceName  
                send(Protocol.CMD_STMON_ON)  
                startHeartbeat()  
                // read loop крутится в ioManager; ждём обрыва  
                waitDisconnect()  
            } else {  
                delay(Protocol.RECONNECT_MS)  
            }  
        }  
    }  
  
    private fun findDevice(): UsbDevice? {  
        val drivers = UsbSerialProber.getDefaultProber().findAllDrivers(usbManager)  
        return drivers.firstOrNull()?.device  
    }  
  
    private suspend fun ensurePermission(dev: UsbDevice): Boolean {  
        if (usbManager.hasPermission(dev)) return true  
        return suspendCancellableCoroutine { cont ->  
            val pi = android.app.PendingIntent.getBroadcast(  
                context, 0,  
                android.content.Intent(ACTION_USB_PERMISSION).setPackage(context.packageName),  
                android.app.PendingIntent.FLAG_IMMUTABLE  
            )  
            val receiver = object : android.content.BroadcastReceiver() {    
                override fun onReceive(c: Context, i: android.content.Intent) {      
                    context.unregisterReceiver(this)      
                    cont.resumeWith(    
                        Result.success(    
                            i.getBooleanExtra(UsbManager.EXTRA_PERMISSION_GRANTED, false)    
                        )    
                    )    
                }      
            }    
            androidx.core.content.ContextCompat.registerReceiver(    
                context, receiver,    
                android.content.IntentFilter(ACTION_USB_PERMISSION),    
                androidx.core.content.ContextCompat.RECEIVER_NOT_EXPORTED    
            )    
            usbManager.requestPermission(dev, pi)  
        }  
    }  
  
    private fun openPort(dev: UsbDevice): Boolean {  
        return try {  
            val driver = UsbSerialProber.getDefaultProber().probeDevice(dev)  
                ?: return false  
            val conn = usbManager.openDevice(dev) ?: return false  
            val p = driver.ports.firstOrNull() ?: return false  
            p.open(conn)    
            p.setParameters(Protocol.BAUD, 8,    
                UsbSerialPort.STOPBITS_1, UsbSerialPort.PARITY_NONE)    
            p.dtr = true   // RP2040/TinyUSB: без DTR прошивка не шлёт ответы    
            p.rts = true    
            port = p    
            startIo(p)  
            true  
        } catch (e: Exception) {  
            Log.w(TAG, "openPort: ${e.message}")  
            closePort()  
            false  
        }  
    }  
  
    private val rxBuf = ByteArrayOutputStream()
  
    private fun startIo(p: UsbSerialPort) {
        val listener = object : SerialInputOutputManager.Listener {
            override fun onNewData(data: ByteArray) {
                synchronized(rxBuf) {
                    // Накапливаем именно байты, не декодируя отдельные USB-блоки.
                    rxBuf.write(data)

                    val bytes = rxBuf.toByteArray()
                    var start = 0

                    // Обрабатываем только полностью полученные строки.
                    for (i in bytes.indices) {
                        if (bytes[i] == '\n'.code.toByte()) {
                            val line = String(
                                bytes,
                                start,
                                i - start,
                                Charsets.UTF_8
                            ).trimEnd('\r')

                            dispatch(line)
                            start = i + 1
                        }
                    }

                    // Незавершённую строку сохраняем до следующего USB-блока.
                    rxBuf.reset()

                    if (start < bytes.size) {
                        rxBuf.write(bytes, start, bytes.size - start)
                    }
                }
            }

            override fun onRunError(e: Exception) {
                Log.w(TAG, "io error: ${e.message}")
                link.value = Link.DISCONNECTED
            }
        }

        ioManager = SerialInputOutputManager(p, listener).also {
            Executors.newSingleThreadExecutor().submit(it)
        }
    }
  
    private fun dispatch(line: String) {
        if (line.isEmpty()) return

        val normalized = line.trim().uppercase()

        // Ответ на heartbeat — только событие для индикатора.
        if (normalized == "PONG") {
            pongs.tryEmit(Unit)
            return
        }

        // Эхо PING от платы.
        // Поддерживает форматы:
        // >>PING
        // 00:00:11>>PING
        // 00:00:11 >> PING
        if (normalized.substringAfterLast(">>", "").trim() == "PING") {
            return
        }

        // Дополнительная защита для строки без префикса.
        if (normalized == "PING") return

        lines.tryEmit(line)
    }
  
    private fun startHeartbeat() {  
        heartbeatJob?.cancel()  
        heartbeatJob = scope.launch {  
            while (isActive && link.value == Link.CONNECTED) {  
                send(Protocol.CMD_PING)  
                delay(Protocol.HEARTBEAT_MS)  
            }  
        }  
    }  
  
    private suspend fun waitDisconnect() {  
        while (running && link.value == Link.CONNECTED) delay(200)  
        heartbeatJob?.cancel()  
        closePort()  
    }  
  
    private fun closePort() {  
        ioManager?.stop(); ioManager = null  
        try { port?.close() } catch (_: Exception) {}  
        port = null  
    }  
  
    companion object {  
        private const val TAG = "SerialWorker"  
        private const val ACTION_USB_PERMISSION = "ru0aog.beaconpanel.USB_PERMISSION"  
    }  
}  