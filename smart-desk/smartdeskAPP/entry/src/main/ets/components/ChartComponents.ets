/**
 * 图表组件库 — 纯 ArkUI 实现，无第三方依赖
 */
import { DataPoint } from '../models/AiModels';

// ===== 周汇总 =====

export interface DaySummary {
  day: string;
  avgFocus: number;
}

export function computeWeekSummary(weekData: DataPoint[]): DaySummary[] {
  const labels: string[] = ['周日', '周一', '周二', '周三', '周四', '周五', '周六'];
  const map: Map<number, number[]> = new Map();
  for (let i = 0; i < weekData.length; i++) {
    const d: Date = new Date(weekData[i].timestamp);
    const key: number = d.getDay();
    if (!map.has(key)) map.set(key, []);
    const arr = map.get(key);
    if (arr) arr.push(weekData[i].focusScore);
  }
  const result: DaySummary[] = [];
  for (let i = 0; i < 7; i++) {
    const scores: number[] | undefined = map.get(i);
    let avg: number = 0;
    if (scores && scores.length > 0) {
      let sum: number = 0;
      for (let j = 0; j < scores.length; j++) sum += scores[j];
      avg = Math.round(sum / scores.length);
    }
    result.push({ day: labels[i], avgFocus: avg });
  }
  return result;
}

// ===== 1. Canvas 折线图 — 专注趋势 =====

@Component
export struct FocusLineChart {
  @Prop @Watch('onDataChange') data: DataPoint[] = [];
  private settings: RenderingContextSettings = new RenderingContextSettings(true);
  private ctx: CanvasRenderingContext2D = new CanvasRenderingContext2D(this.settings);
  private canvasReady: boolean = false;

  onDataChange(): void { if (this.canvasReady) this.draw(); }

  build() {
    Column() {
      if (this.data.length === 0) {
        Text('暂无数据').fontSize(12).fontColor('#999').width('100%').textAlign(TextAlign.Center).height(200)
      } else {
        Canvas(this.ctx)
          .width('100%').height(200)
          .onReady(() => { this.canvasReady = true; this.draw(); })
      }
    }.width('100%').height(200)
  }

  draw(): void {
    const ctx: CanvasRenderingContext2D = this.ctx;
    const w: number = ctx.width;
    const h: number = ctx.height;
    const ml: number = 38; const mr: number = 12; const mt: number = 16; const mb: number = 28;
    const cw: number = w - ml - mr;
    const ch: number = h - mt - mb;
    if (cw <= 0 || ch <= 0) return;

    // 采样到最多 80 个点
    const raw: DataPoint[] = this.data;
    const stride: number = Math.max(1, Math.floor(raw.length / 80));
    const pts: DataPoint[] = [];
    for (let i = 0; i < raw.length; i += stride) pts.push(raw[i]);
    const n: number = pts.length;
    if (n < 2) return;

    ctx.clearRect(0, 0, w, h);

    // 网格
    ctx.strokeStyle = '#E8E8E8';
    ctx.lineWidth = 0.5;
    const yTicks: number[] = [0, 25, 50, 75, 100];
    for (let i = 0; i < yTicks.length; i++) {
      const y: number = mt + ch - (yTicks[i] / 100) * ch;
      ctx.beginPath();
      ctx.moveTo(ml, y);
      ctx.lineTo(w - mr, y);
      ctx.stroke();
    }

    // Y 轴标签
    ctx.fillStyle = '#999';
    ctx.font = '9px sans-serif';
    ctx.textAlign = 'right';
    ctx.textBaseline = 'middle';
    for (let i = 0; i < yTicks.length; i++) {
      const y: number = mt + ch - (yTicks[i] / 100) * ch;
      ctx.fillText(String(yTicks[i]), ml - 6, y);
    }

    // X 轴标签 (取 5 个时间点)
    ctx.textAlign = 'center';
    ctx.textBaseline = 'top';
    const xStep: number = Math.max(1, Math.floor(n / 5));
    for (let i = 0; i < n; i += xStep) {
      const x: number = ml + (i / (n - 1)) * cw;
      const d: Date = new Date(pts[i].timestamp);
      const label: string = `${d.getHours().toString().padStart(2, '0')}:${d.getMinutes().toString().padStart(2, '0')}`;
      ctx.fillText(label, x, h - mb + 6);
    }

    // 面积渐变
    const grad: CanvasGradient = ctx.createLinearGradient(0, mt, 0, mt + ch);
    grad.addColorStop(0, 'rgba(91,155,213,0.35)');
    grad.addColorStop(1, 'rgba(91,155,213,0.02)');

    // 路径
    ctx.beginPath();
    for (let i = 0; i < n; i++) {
      const x: number = ml + (i / Math.max(1, n - 1)) * cw;
      const y: number = mt + ch - (pts[i].focusScore / 100) * ch;
      if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
    }
    // 封闭到基线
    const lastX: number = ml + cw;
    ctx.lineTo(lastX, mt + ch);
    ctx.lineTo(ml, mt + ch);
    ctx.closePath();
    ctx.fillStyle = grad;
    ctx.fill();

    // 折线
    ctx.beginPath();
    for (let i = 0; i < n; i++) {
      const x: number = ml + (i / Math.max(1, n - 1)) * cw;
      const y: number = mt + ch - (pts[i].focusScore / 100) * ch;
      if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
    }
    ctx.strokeStyle = '#5B9BD5';
    ctx.lineWidth = 2;
    ctx.lineJoin = 'round';
    ctx.stroke();

    // 数据点
    ctx.fillStyle = '#5B9BD5';
    for (let i = 0; i < n; i++) {
      const x: number = ml + (i / Math.max(1, n - 1)) * cw;
      const y: number = mt + ch - (pts[i].focusScore / 100) * ch;
      ctx.beginPath();
      ctx.arc(x, y, 2.5, 0, Math.PI * 2);
      ctx.fill();
    }
  }
}

// ===== 2. Canvas 环形图 — 坐姿分布 =====

@Component
export struct PostureDonutChart {
  @Prop @Watch('onDataChange') normalPct: number = 0;
  @Prop @Watch('onDataChange') badPct: number = 0;
  @Prop @Watch('onDataChange') unseatedPct: number = 0;
  private settings: RenderingContextSettings = new RenderingContextSettings(true);
  private ctx: CanvasRenderingContext2D = new CanvasRenderingContext2D(this.settings);
  private canvasReady: boolean = false;

  onDataChange(): void { if (this.canvasReady) this.draw(); }

  build() {
    Stack() {
      Canvas(this.ctx)
        .width(160).height(160)
        .onReady(() => { this.canvasReady = true; this.draw(); })
      // 居中文字
      Column() {
        Text(`${this.normalPct}%`).fontSize(22).fontWeight(FontWeight.Bold).fontColor('#333')
        Text('正常坐姿').fontSize(10).fontColor('#999')
      }.alignItems(HorizontalAlign.Center)
    }.width(160).height(160)
  }

  draw(): void {
    const ctx: CanvasRenderingContext2D = this.ctx;
    const cx: number = 80; const cy: number = 80; const r: number = 58; const lw: number = 16;
    ctx.clearRect(0, 0, 160, 160);

    const total: number = this.normalPct + this.badPct + this.unseatedPct;
    if (total === 0) return;

    const slices: [number, string][] = [
      [this.normalPct / total, '#6BCB77'],
      [this.badPct / total, '#FF8C42'],
      [this.unseatedPct / total, '#FF3B30']
    ];

    let start: number = -Math.PI / 2;
    for (let i = 0; i < slices.length; i++) {
      const frac: number = slices[i][0];
      const color: string = slices[i][1];
      if (frac <= 0) continue;
      const sweep: number = frac * Math.PI * 2;
      ctx.beginPath();
      ctx.arc(cx, cy, r, start, start + sweep);
      ctx.strokeStyle = color;
      ctx.lineWidth = lw;
      ctx.lineCap = 'butt';
      ctx.stroke();
      start += sweep;
    }
  }
}

// ===== 3. 组件柱状图 — 7 日专注 =====

@Component
export struct WeeklyBarChart {
  @Prop weekData: DaySummary[] = [];

  build() {
    Column() {
      if (this.weekData.length === 0) {
        Text('暂无数据').fontSize(12).fontColor('#999').width('100%').textAlign(TextAlign.Center).height(140)
      } else {
        WeeklyBarContent({ data: this.weekData })
      }
    }.width('100%')
  }
}

@Component
struct WeeklyBarContent {
  @Prop data: DaySummary[] = [];

  build() {
    Column({ space: 4 }) {
      Row() {
        ForEach(this.data, (item: DaySummary) => {
          Column({ space: 3 }) {
            Text(`${item.avgFocus}`).fontSize(10).fontColor('#5B9BD5').fontWeight(FontWeight.Medium)
            Column()
              .width(22)
              .height(getBarH(item.avgFocus, this.data))
              .borderRadius({ topLeft: 6, topRight: 6 })
              .linearGradient({
                direction: GradientDirection.Top,
                colors: [['#5B9BD5', 0.0], ['#8EC5FC', 1.0]]
              })
            Text(item.day).fontSize(10).fontColor('#999')
          }.alignItems(HorizontalAlign.Center)
        })
      }
      .width('100%').justifyContent(FlexAlign.SpaceAround).alignItems(VerticalAlign.Bottom)
      Divider().color('#E8E8E8').width('100%').margin({ top: 2 })
    }.width('100%')
  }
}

function getBarH(score: number, data: DaySummary[]): number {
  let maxVal: number = 10;
  for (let i = 0; i < data.length; i++) {
    if (data[i].avgFocus > maxVal) maxVal = data[i].avgFocus;
  }
  const h: number = (score / maxVal) * 100;
  return Math.max(3, h);
}
