import QtQuick

// Absolute times preserve gaps when the machine sleeps or a sensor disappears.
Canvas {
    id: trace
    // The samples to draw, and the times at the two ends of the graph.
    required property var view
    required property string metric
    required property color ink
    property bool compact: false
    readonly property var summary: {
        let low = Infinity, high = -Infinity, sum = 0, count = 0
        // A day has many samples to a pixel. Draw the lowest, the highest and the last
        // of each pixel, which looks the same as drawing them all.
        const points = [], perPixel = (view.end-view.begin)/Math.max(1,width)
        let pixel = -1, bottom = null, top = null, last = null, start = 0, gap = false
        function flush() {
            if (!last) return
            const [a,b] = bottom.time <= top.time ? [bottom,top] : [top,bottom]
            // The sample after a gap may not be drawn itself, but the line still starts anew.
            a.gap = gap
            points.push(a)
            if (b !== a) points.push(b)
            if (last !== b) points.push(last)
        }
        for (const s of view.samples) {
            const v = s[metric], t = s.time
            if (v === undefined || v === null || t < view.begin || t > view.end)
                continue
            if (v < low) low = v
            if (v > high) high = v
            sum += v
            ++count
            const afterGap = !last || t-last.time > 16
            const column = Math.floor((t-view.begin)/perPixel)
            const point = { time: t, value: v, gap: false }
            if (!last) start = t
            if (afterGap || column !== pixel) {
                flush()
                gap = afterGap
                pixel = column
                bottom = top = point
            } else if (v < bottom.value) {
                bottom = point
            } else if (v > top.value) {
                top = point
            }
            last = point
        }
        flush()
        if (!count)
            return { points: [], count: 0, seconds: 0, min: 0, max: 1 }
        const step = metric === "free" ? 1000000 : metric === "rate" ? 1000000 : metric === "fan" ? 5 : 1
        const pad = Math.max((high-low)*0.12,step)
        const floor = metric === "rate" ? low-pad : Math.max(0,low-pad)
        const ceiling = ["memory","cpu","swap"].includes(metric) ? Math.min(100,high+pad) : high+pad
        return { points: points, count: count, seconds: last.time-start, low: low, high: high, avg: sum/count, min: floor, max: ceiling }
    }
    function px(t) { return 4 + (width-8) * (t-view.begin) / Math.max(1,view.end-view.begin) }
    function py(v) { return 4 + (height-8) * (summary.max-v)/(summary.max-summary.min) }
    onSummaryChanged: requestPaint()
    onInkChanged: requestPaint()
    onWidthChanged: requestPaint()
    onHeightChanged: requestPaint()
    onPaint: {
        const ctx = getContext("2d")
        ctx.reset()
        const points = summary.points
        const gradient = ctx.createLinearGradient(0,0,0,height)
        gradient.addColorStop(0, Qt.alpha(ink,compact ? 0.18 : 0.32))
        gradient.addColorStop(1, Qt.alpha(ink,0.01))
        ctx.lineWidth = compact ? 1.5 : 2.2
        ctx.lineJoin = "round"
        ctx.lineCap = "round"
        ctx.strokeStyle = ink
        for (let i=0; i<points.length;) {
            const first = i
            ctx.beginPath()
            ctx.moveTo(px(points[i].time),py(points[i].value))
            while (++i < points.length && !points[i].gap)
                ctx.lineTo(px(points[i].time),py(points[i].value))
            ctx.stroke()
            const x = px(points[i-1].time)
            ctx.lineTo(x,height)
            ctx.lineTo(px(points[first].time),height)
            ctx.closePath()
            ctx.fillStyle = gradient
            ctx.fill()
            if (i === first+1 || i === points.length) {
                ctx.beginPath()
                ctx.arc(x,py(points[i-1].value), compact ? 2 : 3.5, 0, Math.PI*2)
                ctx.fillStyle = ink
                ctx.fill()
            }
        }
    }
}
