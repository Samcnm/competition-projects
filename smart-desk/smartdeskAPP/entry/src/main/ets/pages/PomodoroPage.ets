/**
 * 学习番茄钟 — 后台计时持久化
 */
import { router } from '@kit.ArkUI';
import { promptAction } from '@kit.ArkUI';
import { vibrator } from '@kit.SensorServiceKit';
import { sendCommandEx, CmdParams } from '../service/IotdaService';

const Blue: string = '#5B9BD5';
const Green: string = '#6BCB77';
const Bg: string = '#F0F4F8';

// ===== 模块级持久状态（退出页面不丢失）=====

let _state: string = 'IDLE';   // IDLE | FOCUS_RUNNING | FOCUS_PAUSED | BREAK_RUNNING | BREAK_PAUSED
let _remaining: number = 1500;
let _total: number = 1500;
let _cycles: number = 0;
let _focusMin: number = 25;
let _breakMin: number = 5;
let _isBreak: boolean = false;
let _records: string[] = [];
let _timerId: number = -1;

function persist(): void {
  if (_timerId !== -1) { clearInterval(_timerId); _timerId = -1; }
  _timerId = setInterval(() => {
    if (_remaining > 0) {
      _remaining--;
    } else {
      onBgEnd();
    }
  }, 1000);
}

async function flash(): Promise<void> {
  const pattern: string[] = ['ON', 'OFF', 'ON', 'OFF', 'ON', 'OFF'];
  for (let i = 0; i < pattern.length; i++) {
    try {
      const p: CmdParams = { onoff: pattern[i] };
      await sendCommandEx('light_control', p);
    } catch (e) { /* ignore */ }
    await new Promise<void>((resolve: (value: void) => void) => setTimeout(resolve, 300));
  }
}

function onBgEnd(): void {
  if (_timerId !== -1) { clearInterval(_timerId); _timerId = -1; }
  if (_isBreak) {
    _state = 'IDLE';
    _isBreak = false;
    _remaining = _focusMin * 60;
    _total = _remaining;
    flash();
    promptAction.showToast({ message: '休息结束，准备开始新番茄！', duration: 2000 });
  } else {
    _cycles++;
    const now: Date = new Date();
    const hm: string = `${now.getHours().toString().padStart(2, '0')}:${now.getMinutes().toString().padStart(2, '0')}`;
    _records.unshift(`🍅 第${_cycles}个番茄完成 ${hm}`);
    if (_records.length > 20) _records.pop();
    _isBreak = true;
    _remaining = _breakMin * 60;
    _total = _remaining;
    _state = 'BREAK_RUNNING';
    flash();
    try {
      vibrator.startVibration({ type: 'time', duration: 500 }, { usage: 'notification' });
    } catch (e) { /* ignore */ }
    promptAction.showToast({ message: '番茄完成！休息一下吧 🍅', duration: 2000 });
    persist();
  }
}

// ===== 环形进度条 =====

@Component
struct CountdownRing {
  @Prop @Watch('onDataChange') remainingSeconds: number = 1500;
  @Prop totalSeconds: number = 1500;
  @Prop color: string = Blue;
  private settings: RenderingContextSettings = new RenderingContextSettings(true);
  private ctx: CanvasRenderingContext2D = new CanvasRenderingContext2D(this.settings);
  private canvasReady: boolean = false;

  onDataChange(): void { if (this.canvasReady) this.draw(); }

  build() {
    Canvas(this.ctx)
      .width(220).height(220)
      .onReady(() => { this.canvasReady = true; this.draw(); })
  }

  draw(): void {
    const ctx: CanvasRenderingContext2D = this.ctx;
    const cx: number = 110; const cy: number = 110; const r: number = 90; const lw: number = 10;
    ctx.clearRect(0, 0, 220, 220);
    ctx.beginPath();
    ctx.arc(cx, cy, r, 0, Math.PI * 2);
    ctx.strokeStyle = '#E8E8E8';
    ctx.lineWidth = lw;
    ctx.lineCap = 'round';
    ctx.stroke();
    const ratio: number = this.totalSeconds > 0 ? this.remainingSeconds / this.totalSeconds : 0;
    if (ratio > 0) {
      ctx.beginPath();
      ctx.arc(cx, cy, r, -Math.PI / 2, -Math.PI / 2 + ratio * Math.PI * 2);
      ctx.strokeStyle = this.color;
      ctx.lineWidth = lw;
      ctx.lineCap = 'round';
      ctx.stroke();
    }
  }
}

// ===== 页面 =====

@Entry
@Component
struct PomodoroPage {
  @State timerState: string = _state;
  @State remainingSeconds: number = _remaining;
  @State totalSeconds: number = _total;
  @State completedCycles: number = _cycles;
  @State focusDuration: number = _focusMin;
  @State breakDuration: number = _breakMin;
  @State isBreak: boolean = _isBreak;
  @State showSettings: boolean = false;
  @State records: string[] = _records;
  private syncTimer: number = -1;

  aboutToAppear(): void {
    this.syncUi();
    this.syncTimer = setInterval(() => { this.syncUi(); }, 1000);
  }

  aboutToDisappear(): void {
    if (this.syncTimer !== -1) { clearInterval(this.syncTimer); this.syncTimer = -1; }
  }

  formatTime(s: number): string {
    const m: number = Math.floor(s / 60);
    const sec: number = s % 60;
    return `${m.toString().padStart(2, '0')}:${sec.toString().padStart(2, '0')}`;
  }

  ringColor(): string {
    if (this.timerState === 'BREAK_RUNNING' || this.timerState === 'BREAK_PAUSED') return Green;
    return Blue;
  }

  isRunning(): boolean {
    return this.timerState === 'FOCUS_RUNNING' || this.timerState === 'BREAK_RUNNING';
  }

  stateLabel(): string {
    if (this.timerState === 'IDLE') return '准备开始';
    if (this.timerState === 'FOCUS_RUNNING') return '专注中';
    if (this.timerState === 'FOCUS_PAUSED') return '已暂停';
    if (this.timerState === 'BREAK_RUNNING') return '休息中';
    if (this.timerState === 'BREAK_PAUSED') return '休息暂停';
    return '';
  }

  btnLabel(): string {
    if (this.timerState === 'IDLE') return '▶ 开始专注';
    if (this.timerState === 'FOCUS_RUNNING') return '⏸ 暂停';
    if (this.timerState === 'FOCUS_PAUSED') return '▶ 继续';
    if (this.timerState === 'BREAK_RUNNING') return '⏸ 暂停';
    if (this.timerState === 'BREAK_PAUSED') return '▶ 继续';
    return '▶ 开始';
  }

  syncUi(): void {
    this.timerState = _state;
    this.remainingSeconds = _remaining;
    this.totalSeconds = _total;
    this.completedCycles = _cycles;
    this.isBreak = _isBreak;
    this.focusDuration = _focusMin;
    this.breakDuration = _breakMin;
    this.records = _records;
  }

  onStart(): void {
    if (_state === 'IDLE') {
      _state = 'FOCUS_RUNNING';
      persist();
    } else if (_state === 'FOCUS_PAUSED') {
      _state = 'FOCUS_RUNNING';
      persist();
    } else if (_state === 'BREAK_PAUSED') {
      _state = 'BREAK_RUNNING';
      persist();
    }
    this.syncUi();
  }

  onPause(): void {
    if (_timerId !== -1) { clearInterval(_timerId); _timerId = -1; }
    if (_state === 'FOCUS_RUNNING') _state = 'FOCUS_PAUSED';
    else if (_state === 'BREAK_RUNNING') _state = 'BREAK_PAUSED';
    this.syncUi();
  }

  onReset(): void {
    if (_timerId !== -1) { clearInterval(_timerId); _timerId = -1; }
    _state = 'IDLE';
    _isBreak = false;
    _remaining = _focusMin * 60;
    _total = _remaining;
    this.syncUi();
  }

  skipBreak(): void {
    if (_timerId !== -1) { clearInterval(_timerId); _timerId = -1; }
    _state = 'IDLE';
    _isBreak = false;
    _remaining = _focusMin * 60;
    _total = _remaining;
    this.syncUi();
  }

  onFocusChange(v: number): void {
    _focusMin = v;
    if (_state === 'IDLE') {
      _remaining = v * 60;
      _total = _remaining;
    }
  }

  onBreakChange(v: number): void {
    _breakMin = v;
  }

  build() {
    Column() {
      Row() {
        Text('← 返回').fontSize(15).fontColor('#FFFFFF').onClick(() => { router.back(); })
        Blank()
        Text('学习番茄钟').fontSize(20).fontWeight(FontWeight.Bold).fontColor('#FFFFFF')
      }
      .width('100%').padding(18).backgroundColor(Blue)

      Scroll() {
        Column({ space: 16 }) {
          Row() {
            Text(`已完成 ${this.completedCycles} 个番茄 🍅`).fontSize(15).fontWeight(FontWeight.Medium).fontColor('#333')
          }.width('100%').padding(14).backgroundColor('#FFF').borderRadius(14).justifyContent(FlexAlign.Center)

          Stack() {
            CountdownRing({
              remainingSeconds: this.remainingSeconds,
              totalSeconds: this.totalSeconds,
              color: this.ringColor()
            })
            Column({ space: 4 }) {
              Text(this.formatTime(this.remainingSeconds))
                .fontSize(48).fontWeight(FontWeight.Bold)
                .fontColor(this.isRunning() ? (this.isBreak ? Green : Blue) : '#999')
              Text(this.stateLabel())
                .fontSize(16).fontColor(this.isRunning() ? '#555' : '#999')
            }.alignItems(HorizontalAlign.Center)
          }.width('100%').alignContent(Alignment.Center)

          Row({ space: 14 }) {
            // 主按钮：根据状态自动切换 开始/暂停/继续
            Button(this.btnLabel())
              .fontSize(16).height(48).layoutWeight(3).borderRadius(12)
              .backgroundColor(this.isRunning() ? '#FF9500' : Blue).fontColor('#FFFFFF')
              .onClick(() => {
                if (this.isRunning()) this.onPause(); else this.onStart();
              })

            // 重置
            Button('↺ 重置')
              .fontSize(16).height(48).layoutWeight(1).borderRadius(12)
              .backgroundColor('#E5E5EA').fontColor('#666')
              .onClick(() => { this.onReset(); })
          }.width('100%')

          if (this.isBreak && (this.timerState === 'BREAK_RUNNING' || this.timerState === 'BREAK_PAUSED')) {
            Button('跳过休息，直接开始').fontSize(14).height(40).width('100%').borderRadius(10)
              .backgroundColor('#FFF').fontColor('#FF9500')
              .onClick(() => { this.skipBreak(); })
          }

          Column() {
            Row() {
              Text('⚙ 设置').fontSize(14).fontWeight(FontWeight.Medium).fontColor('#555').layoutWeight(1)
              Text(this.showSettings ? '▲' : '▼').fontSize(12).fontColor('#999')
            }.width('100%').onClick(() => { this.showSettings = !this.showSettings; })

            if (this.showSettings) {
              Column({ space: 10 }) {
                Column({ space: 4 }) {
                  Row() { Text('专注时长').fontSize(12).fontColor('#888'); Blank(); Text(`${this.focusDuration} 分钟`).fontSize(13).fontWeight(FontWeight.Medium).fontColor('#333') }.width('100%')
                  Slider({ value: this.focusDuration, min: 10, max: 60, step: 5 })
                    .width('100%').height(40)
                    .onChange((v: number) => { this.onFocusChange(v); })
                }.width('100%')
                Column({ space: 4 }) {
                  Row() { Text('休息时长').fontSize(12).fontColor('#888'); Blank(); Text(`${this.breakDuration} 分钟`).fontSize(13).fontWeight(FontWeight.Medium).fontColor('#333') }.width('100%')
                  Slider({ value: this.breakDuration, min: 1, max: 15, step: 1 })
                    .width('100%').height(40)
                    .onChange((v: number) => { this.onBreakChange(v); })
                }.width('100%')
              }.width('100%').margin({ top: 10 })
            }
          }.width('100%').padding(14).backgroundColor('#FFF').borderRadius(14)

          Column() {
            Text('📋 今日记录').fontSize(14).fontWeight(FontWeight.Medium).fontColor('#555').width('100%').margin({ bottom: 6 })
            if (this.records.length === 0) {
              Text('还没有完成记录，开始第一个番茄吧').fontSize(12).fontColor('#999').width('100%')
            } else {
              ForEach(this.records, (r: string) => {
                Text(r).fontSize(13).fontColor('#555').width('100%').padding({ top: 4, bottom: 4 })
              })
            }
          }.width('100%').padding(14).backgroundColor('#FFF').borderRadius(14)

          Blank().height(20)
        }.width('100%').padding({ left: 16, right: 16, top: 14 })
      }.layoutWeight(1).scrollBar(BarState.Off).backgroundColor(Bg)
    }.width('100%').height('100%')
  }
}
