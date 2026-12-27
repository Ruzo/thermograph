import QtQuick

// Absolute times preserve gaps when the machine sleeps or a sensor disappears.
Canvas {
    id: trace
    required property var samples
    required property string metric
    required property color ink
    required property real beginTime
    required property real endTime
    property bool compact: false
    readonly property var summary: {
        let low = Infinity, high = -Infinity, sum = 0, count = 0, points = []
        for (const s of samples) {
            const v = s[metric]
            if (v === undefined || v === null || s.time < beginTime || s.time > endTime)
                continue
            low = Math.min(v,low)
            high = Math.max(v,high)
            sum += v
            ++count
            points.push([s.time, v])
        }
        if (!count)
            return { points: [], min: 0, max: 1 }
        const step = metric === "free" ? 1000000 : metric === "rate" ? 1000000 : metric === "fan" ? 5 : 1
        const pad = Math.max((high-low)*0.12,step)
        const floor = metric === "rate" ? low-pad : Math.max(0,low-pad)
        const ceiling = ["memory","cpu","swap"].includes(metric) ? Math.min(100,high+pad) : high+pad
        return { points: points, low: low, high: high, avg: sum/count, min: floor, max: ceiling }
    }
    function px(t) { return 4 + (width-8) * (t-beginTime) / Math.max(1,endTime-beginTime) }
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
            ctx.moveTo(px(points[i][0]),py(points[i][1]))
            while (++i < points.length && points[i][0]-points[i-1][0] <= 16)
                ctx.lineTo(px(points[i][0]),py(points[i][1]))
            ctx.stroke()
            const x = px(points[i-1][0])
            ctx.lineTo(x,height)
            ctx.lineTo(px(points[first][0]),height)
            ctx.closePath()
            ctx.fillStyle = gradient
            ctx.fill()
            if (i === first+1 || i === points.length) {
                ctx.beginPath()
                ctx.arc(x,py(points[i-1][1]), compact ? 2 : 3.5, 0, Math.PI*2)
                ctx.fillStyle = ink
                ctx.fill()
            }
        }
    }
}
