package com.asanseer.guard

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.horizontalDrag
import androidx.compose.foundation.layout.*
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.drawText
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import kotlin.math.roundToInt

private val METRICS = listOf("Vibration" to "mg", "Strongest jolt" to "mg", "Time per floor" to "s")
private val Series = Color(0xFFC98500); private val High = Color(0xFFE5484D)
private fun Double.one() = ((this * 10).roundToInt() / 10.0).toString().removeSuffix(".0")

/** One point per trip, the learned normal range shaded, trips above it as red diamonds. */
@Composable
fun TripGraph(data: Trips) {
    var metric by remember { mutableIntStateOf(0) }
    var picked by remember(data, metric) { mutableStateOf<Int?>(null) }
    var table by remember { mutableStateOf(false) }
    val (name, unit) = METRICS[metric]
    val t = data.trips; val v = t.map { it.x[metric] }; val r = data.range?.get(metric)
    fun high(i: Int) = r != null && v[i] > r[1]
    Choices(listOf(0 to "Vibration", 1 to "Jolts", 2 to "Trip time"), metric) { metric = it }
    val p = picked?.takeIf { it < t.size }
    Text(if (p == null) "Touch the graph to see a trip" else "${v[p].one()} $unit${if (high(p)) ", above normal" else ""}  ·  ${at(t[p].ts)}", color = if (p == null) Muted else if (high(p)) Bad else Ink, fontSize = 14.sp)
    val measure = rememberTextMeasurer(); val label = TextStyle(color = Muted, fontSize = 11.sp)
    Canvas(Modifier.fillMaxWidth().height(190.dp)
        .semantics { contentDescription = "$name of the last ${t.size} trips in $unit, ${v.indices.count(::high)} above the normal range" }
        .pointerInput(data, metric) {
            awaitEachGesture {
                fun pick(x: Float) { val left = 36.dp.toPx() + 8.dp.toPx(); val w = size.width - left - 8.dp.toPx(); picked = if (t.size < 2) 0 else ((x - left) / w * (t.size - 1)).roundToInt().coerceIn(0, t.size - 1) }
                val down = awaitFirstDown(); pick(down.position.x)
                horizontalDrag(down.id) { pick(it.position.x); it.consume() }
            }
        }) {
        val left = 36.dp.toPx(); val right = size.width; val top = 8.dp.toPx(); val bottom = size.height - 22.dp.toPx(); val pad = 8.dp.toPx()
        val max = maxOf(v.max(), r?.get(1) ?: 0.0, 1.0) * 1.1
        val step = listOf(1, 2, 5, 10, 20, 50, 100, 200, 500, 1000, 2000, 5000).firstOrNull { max / it <= 4 } ?: 10000
        fun x(i: Int) = if (t.size > 1) left + pad + i * (right - left - 2 * pad) / (t.size - 1) else (left + right) / 2
        fun y(n: Double) = (bottom - n / max * (bottom - top)).toFloat()
        if (r != null) { val lo = (2 * r[0] - r[1]).coerceAtLeast(0.0); drawRect(Good, Offset(left, y(r[1])), Size(right - left, y(lo) - y(r[1])), .15f) }
        for (n in 0..(max / step).toInt()) {
            val yy = y((n * step).toDouble()); drawLine(Line, Offset(left, yy), Offset(right, yy), 1.dp.toPx())
            val m = measure.measure("${n * step}", label); drawText(m, topLeft = Offset(left - 6.dp.toPx() - m.size.width, yy - m.size.height / 2))
        }
        drawPath(Path().apply { v.forEachIndexed { i, n -> if (i == 0) moveTo(x(i), y(n)) else lineTo(x(i), y(n)) } }, Series, style = Stroke(2.dp.toPx(), join = StrokeJoin.Round))
        val d = 5.5.dp.toPx()
        v.forEachIndexed { i, n ->
            val c = Offset(x(i), y(n))
            if (high(i)) { val mark = Path().apply { moveTo(c.x, c.y - d); lineTo(c.x + d, c.y); lineTo(c.x, c.y + d); lineTo(c.x - d, c.y); close() }; drawPath(mark, High); drawPath(mark, CardColor, style = Stroke(1.dp.toPx())) }
            else if (t.size <= 40) { drawCircle(CardColor, 5.dp.toPx(), c); drawCircle(Series, 4.dp.toPx(), c) }
        }
        if (p != null) drawLine(Muted, Offset(x(p), top), Offset(x(p), bottom), 1.dp.toPx())
        drawText(measure.measure(at(t.first().ts), label), topLeft = Offset(left, bottom + 5.dp.toPx()))
        if (t.size > 1) { val m = measure.measure(at(t.last().ts), label); drawText(m, topLeft = Offset(right - m.size.width, bottom + 5.dp.toPx())) }
    }
    Text(if (r == null) "$name, $unit. The normal range appears after 30 trips." else "$name, $unit. Green band: normal range. Red diamonds: above normal.", color = Muted, fontSize = 13.sp)
    TextButton({ table = !table }, contentPadding = PaddingValues(0.dp)) { Text(if (table) "Hide the table" else "Show as a table") }
    if (table) t.indices.reversed().take(20).forEach { i ->
        Row(Modifier.fillMaxWidth()) {
            Text(at(t[i].ts), Modifier.weight(1.3f), fontSize = 14.sp); Text(shortFloor(t[i].to), Modifier.weight(.8f), fontSize = 14.sp)
            Text("${v[i].one()} $unit" + if (high(i)) ", high" else "", Modifier.weight(1f), color = if (high(i)) Bad else Ink, fontSize = 14.sp)
        }
    }
}

@Composable
fun Bars(values: List<Int>, what: String, axis: List<String>) {
    val max = values.max().coerceAtLeast(1)
    Text("Highest: ${values.max()}", color = Muted, fontSize = 13.sp)
    Canvas(Modifier.fillMaxWidth().height(110.dp).semantics { contentDescription = "$what, highest ${values.max()}" }) {
        val slot = size.width / values.size; val gap = (slot * .25f).coerceAtMost(4.dp.toPx())
        values.forEachIndexed { i, n -> val h = size.height * n / max; drawRoundRect(Amber, Offset(i * slot + gap / 2, size.height - h), Size(slot - gap, h), CornerRadius(2.dp.toPx())) }
        drawLine(Line, Offset(0f, size.height), Offset(size.width, size.height), 1.dp.toPx())
    }
    Row(Modifier.fillMaxWidth(), Arrangement.SpaceBetween) { axis.forEach { Text(it, color = Muted, fontSize = 12.sp) } }
}
