package ru0aog.beaconpanel.ui

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Color as AndroidColor
import android.graphics.Paint
import android.graphics.Rect
import android.net.Uri
import android.provider.DocumentsContract
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import java.io.ByteArrayOutputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder

@Composable
fun SstvAndStatsTab(
    statsLines: List<String>,
    onRefreshStats: () -> Unit
) {
    val ctx = LocalContext.current
    var slot by remember { mutableIntStateOf(1) }
    var isHd by remember { mutableStateOf(false) }
    var previewBmp by remember { mutableStateOf<Bitmap?>(null) }
    var statusMsg by remember { mutableStateOf("Выберите фото из галереи и запишите в слот PIC_01..03.BMP") }

    val targetW = if (isHd) 640 else 320
    val targetH = if (isHd) 496 else 256

    LaunchedEffect(Unit) {
        if (previewBmp == null) {
            previewBmp = makeColorBars(320, 256)
        }
    }

    val galleryLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.GetContent()
    ) { uri: Uri? ->
        if (uri != null) {
            try {
                val bmp = loadAndFitBitmap(ctx, uri, targetW, targetH)
                if (bmp != null) {
                    previewBmp = bmp
                    statusMsg = "Фото подготовлено: ${targetW}×${targetH} (${if (isHd) "HD ~930 КБ" else "Стандарт ~240 КБ"})"
                } else {
                    statusMsg = "Ошибка: не удалось декодировать изображение"
                }
            } catch (e: Exception) {
                statusMsg = "Ошибка загрузки фото: ${e.message}"
            }
        }
    }

    val folderLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocumentTree()
    ) { treeUri: Uri? ->
        val bmp = previewBmp ?: return@rememberLauncherForActivityResult
        if (treeUri != null) {
            try {
                val fileName = "PIC_${slot.toString().padStart(2, '0')}.BMP"
                val bmpBytes = encodeBmp24(bmp)
                writeToUsbTree(ctx, treeUri, fileName, bmpBytes)
                statusMsg = "Готово! Файл $fileName (${bmpBytes.size / 1024} КБ) записан на маяк"
            } catch (e: Exception) {
                statusMsg = "Ошибка записи на USB-диск: ${e.message}"
            }
        }
    }

    Column(
        modifier = Modifier
            .fillMaxSize()
            .verticalScroll(rememberScrollState())
            .padding(10.dp),
        verticalArrangement = Arrangement.spacedBy(10.dp)
    ) {
        // --- Блок 1: Загрузка картинки SSTV ---
        Card(modifier = Modifier.fillMaxWidth()) {
            Column(Modifier.padding(10.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text("Картинка SSTV (PIC_01..03.BMP)", fontWeight = FontWeight.Bold, fontSize = 15.sp)

                Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    (1..3).forEach { s ->
                        FilterChip(
                            selected = (slot == s),
                            onClick = { slot = s },
                            label = { Text("Слот #$s") }
                        )
                    }
                }

                Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    FilterChip(
                        selected = !isHd,
                        onClick = {
                            isHd = false
                            previewBmp?.let { previewBmp = resizeExact(it, 320, 256) }
                        },
                        label = { Text("320×256 Стандарт") }
                    )
                    FilterChip(
                        selected = isHd,
                        onClick = {
                            isHd = true
                            previewBmp?.let { previewBmp = resizeExact(it, 640, 496) }
                        },
                        label = { Text("640×496 HD") }
                    )
                }

                previewBmp?.let { bmp ->
                    Box(
                        modifier = Modifier
                            .fillMaxWidth()
                            .height(180.dp)
                            .background(Color.Black),
                        contentAlignment = Alignment.Center
                    ) {
                        Image(
                            bitmap = bmp.asImageBitmap(),
                            contentDescription = "Предпросмотр SSTV",
                            modifier = Modifier.fillMaxHeight()
                        )
                    }
                }

                Text(statusMsg, fontSize = 12.sp, color = Color(0xFF333333))

                Row(horizontalArrangement = Arrangement.spacedBy(8.dp), modifier = Modifier.fillMaxWidth()) {
                    Button(
                        onClick = { galleryLauncher.launch("image/*") },
                        modifier = Modifier.weight(1f)
                    ) {
                        Text("Из галереи")
                    }
                    OutlinedButton(
                        onClick = { folderLauncher.launch(null) },
                        modifier = Modifier.weight(1f)
                    ) {
                        Text("Записать #$slot")
                    }
                }
            }
        }

        // --- Блок 2: Окно состояния (STATS) ---
        Card(modifier = Modifier.fillMaxWidth()) {
            Column(Modifier.padding(10.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.SpaceBetween
                ) {
                    Text("Состояние системы (STATS)", fontWeight = FontWeight.Bold, fontSize = 15.sp)
                    OutlinedButton(onClick = onRefreshStats) {
                        Text("Обновить")
                    }
                }

                val bodyText = if (statsLines.isEmpty()) {
                    "Нажмите «Обновить» для запроса телеметрии STATS с маяка"
                } else {
                    statsLines.joinToString("\n")
                }

                Box(
                    modifier = Modifier
                        .fillMaxWidth()
                        .background(Color(0xFFF3F4F6))
                        .padding(8.dp)
                ) {
                    Text(
                        text = bodyText,
                        fontSize = 11.sp,
                        fontFamily = FontFamily.Monospace,
                        lineHeight = 14.sp
                    )
                }
            }
        }
    }
}

private fun makeColorBars(w: Int, h: Int): Bitmap {
    val bmp = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888)
    val canvas = Canvas(bmp)
    val paint = Paint()
    val colors = intArrayOf(
        AndroidColor.rgb(235, 235, 235),
        AndroidColor.rgb(235, 235, 0),
        AndroidColor.rgb(0, 235, 235),
        AndroidColor.rgb(0, 235, 0),
        AndroidColor.rgb(235, 0, 235),
        AndroidColor.rgb(235, 0, 0),
        AndroidColor.rgb(0, 0, 235),
        AndroidColor.rgb(16, 16, 16)
    )
    for (i in colors.indices) {
        paint.color = colors[i]
        val left = (i * w) / colors.size
        val right = ((i + 1) * w) / colors.size
        canvas.drawRect(left.toFloat(), 0f, right.toFloat(), h.toFloat(), paint)
    }
    return bmp
}

private fun resizeExact(src: Bitmap, w: Int, h: Int): Bitmap {
    if (src.width == w && src.height == h) return src
    return Bitmap.createScaledBitmap(src, w, h, true)
}

private fun loadAndFitBitmap(ctx: Context, uri: Uri, tw: Int, th: Int): Bitmap? {
    val raw = ctx.contentResolver.openInputStream(uri)?.use { BitmapFactory.decodeStream(it) } ?: return null
    val out = Bitmap.createBitmap(tw, th, Bitmap.Config.ARGB_8888)
    val canvas = Canvas(out)
    canvas.drawColor(AndroidColor.BLACK)

    val scale = minOf(tw.toFloat() / raw.width, th.toFloat() / raw.height)
    val dw = (raw.width * scale).toInt().coerceAtLeast(1)
    val dh = (raw.height * scale).toInt().coerceAtLeast(1)
    val dx = (tw - dw) / 2
    val dy = (th - dh) / 2

    val paint = Paint(Paint.FILTER_BITMAP_FLAG)
    canvas.drawBitmap(raw, null, Rect(dx, dy, dx + dw, dy + dh), paint)
    if (raw != out) raw.recycle()
    return out
}

private fun encodeBmp24(bmp: Bitmap): ByteArray {
    val w = bmp.width
    val h = bmp.height
    val stride = ((w * 3) + 3) and 3.inv()
    val imgBytes = stride * h
    val fileSize = 54 + imgBytes

    val hdr = ByteBuffer.allocate(54).order(ByteOrder.LITTLE_ENDIAN)
    hdr.put('B'.code.toByte())
    hdr.put('M'.code.toByte())
    hdr.putInt(fileSize)
    hdr.putShort(0)
    hdr.putShort(0)
    hdr.putInt(54)
    hdr.putInt(40)
    hdr.putInt(w)
    hdr.putInt(h)
    hdr.putShort(1)
    hdr.putShort(24)
    hdr.putInt(0)
    hdr.putInt(imgBytes)
    hdr.putInt(2835)
    hdr.putInt(2835)
    hdr.putInt(0)
    hdr.putInt(0)

    val out = ByteArrayOutputStream(fileSize + 4096)
    out.write(hdr.array())

    val pixels = IntArray(w)
    val rowBuf = ByteArray(stride)
    for (y in h - 1 downTo 0) {
        bmp.getPixels(pixels, 0, w, 0, y, w, 1)
        for (x in 0 until w) {
            val c = pixels[x]
            val off = x * 3
            rowBuf[off]     = (c and 0xFF).toByte()
            rowBuf[off + 1] = ((c shr 8) and 0xFF).toByte()
            rowBuf[off + 2] = ((c shr 16) and 0xFF).toByte()
        }
        for (p in w * 3 until stride) rowBuf[p] = 0
        out.write(rowBuf)
    }
    val pad = (-out.size()) and 4095
    if (pad > 0) out.write(ByteArray(pad))
    return out.toByteArray()
}

private fun writeToUsbTree(ctx: Context, treeUri: Uri, fileName: String, data: ByteArray) {
    val resolver = ctx.contentResolver
    val treeDocId = DocumentsContract.getTreeDocumentId(treeUri)
    val dirUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, treeDocId)
    val childrenUri = DocumentsContract.buildChildDocumentsUriUsingTree(treeUri, treeDocId)

    var targetUri: Uri? = null
    resolver.query(
        childrenUri,
        arrayOf(DocumentsContract.Document.COLUMN_DOCUMENT_ID, DocumentsContract.Document.COLUMN_DISPLAY_NAME),
        null, null, null
    )?.use { cur ->
        while (cur.moveToNext()) {
            val docId = cur.getString(0)
            val name = cur.getString(1) ?: ""
            if (name.equals(fileName, ignoreCase = true)) {
                targetUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, docId)
                break
            }
        }
    }

    if (targetUri == null) {
        targetUri = DocumentsContract.createDocument(resolver, dirUri, "image/bmp", fileName)
            ?: throw IllegalStateException("Не удалось создать $fileName на USB-диске")
    }

    resolver.openOutputStream(targetUri!!, "wt")?.use { os ->
        os.write(data)
        os.flush()
    } ?: throw IllegalStateException("Не удалось открыть поток записи для $fileName")
}

