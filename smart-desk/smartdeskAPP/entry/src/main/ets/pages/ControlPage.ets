/**
 * 智能书桌 — 设备详情控制页
 */
import { sendCommandEx, queryDeviceShadow, SensorData, CmdParams } from '../service/IotdaService';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { vibrator } from '@kit.SensorServiceKit';

const Blue = '#5B9BD5'; const Red = '#E85D75'; const Bg = '#F0F4F8';
const SMOKE_THRESHOLD = 500; // 有害气体浓度超标阈值 (PPM)

@Entry
@Component
struct ControlPage {
  @State temp: string = '--'; @State humi: string = '--'; @State lux: string = '--';
  @State lightOn: boolean = false; @State bright: number = 80;
  @State lift: string = 'STOP'; @State autoLight: boolean = false; @State autoFan: boolean = false;
  @State fanMode: string = 'AUTO'; @State msg: string = ''; @State showM: boolean = false;
  @State smokePPM: string = '--'; @State showSmokeAlert: boolean = false;
  private timer: number = -1;
  private smokeAlerted: boolean = false;
  private smokeCooldown: number = -1;
  private lastSmokeLog: number = 0;
  private pendingLight: string = '';
  private pendingAutoLight: string = '';
  private pendingAutoFan: string = '';
  private cmdTime: number = 0;

  aboutToAppear(): void { this.load(); this.timer = setInterval(() => this.load(), 3000); }
  aboutToDisappear(): void { if (this.timer !== -1) clearInterval(this.timer); if (this.smokeCooldown !== -1) clearTimeout(this.smokeCooldown); }

  async load(): Promise<void> {
    try {
      const d: SensorData = await queryDeviceShadow();
      this.temp = d.temperature; this.humi = d.humidity; this.lux = d.illumination;
      this.smokePPM = d.smokePPM;
      // ---- 有害气体超标检测 ----
      const ppm = parseFloat(d.smokePPM);
      // 每 10 秒打一次日志方便排查
      if (Date.now() - this.lastSmokeLog > 10000) {
        hilog.info(0x0001, 'ControlPage', `smokePPM raw="${d.smokePPM}" ppm=${ppm} threshold=${SMOKE_THRESHOLD} alerted=${this.smokeAlerted} cooldown=${this.smokeCooldown !== -1}`);
        this.lastSmokeLog = Date.now();
      }
      if (!isNaN(ppm) && ppm >= SMOKE_THRESHOLD) {
        if (!this.smokeAlerted && this.smokeCooldown === -1) {
          this.smokeAlerted = true;
          this.showSmokeAlert = true;
          this.vibrateAlert();
          hilog.warn(0x0001, 'ControlPage', `SMOKE ALERT! ppm=${ppm}`);
        }
      } else if (!isNaN(ppm)) {
        // 浓度正常，重置所有状态
        if (this.smokeAlerted || this.smokeCooldown !== -1) {
          hilog.info(0x0001, 'ControlPage', `smoke cleared, reset state`);
        }
        this.smokeAlerted = false;
        if (this.smokeCooldown !== -1) { clearTimeout(this.smokeCooldown); this.smokeCooldown = -1; }
      }
      this.lift = d.liftStatus;
      // 15 秒超时兜底：不管设备有没有确认，接受影子真实状态
      const expired = this.cmdTime > 0 && Date.now() - this.cmdTime > 15000;
      if (expired) { this.pendingLight = ''; this.pendingAutoLight = ''; this.pendingAutoFan = ''; this.cmdTime = 0; }
      // 无待确认 or 已超时 → 影子说了算
      if (this.pendingLight === '') {
        this.lightOn = d.lightStatus === 'ON';
      } else if (d.lightStatus === this.pendingLight) {
        this.pendingLight = '';
      }
      if (this.pendingAutoLight === '') {
        this.autoLight = d.autoStatus === 'ON';
      } else if (d.autoStatus === this.pendingAutoLight) {
        this.pendingAutoLight = '';
      }
      if (this.pendingAutoFan === '') {
        this.autoFan = d.autoStatus === 'ON';
      } else if (d.autoStatus === this.pendingAutoFan) {
        this.pendingAutoFan = '';
      }
      hilog.info(0x0001, 'ControlPage', `UI: temp=${this.temp} humi=${this.humi} lux=${this.lux} light=${this.lightOn} lift=${this.lift} pending=${this.pendingLight} shadow=${d.lightStatus}`);
    } catch (e) { this.toast('设备数据加载失败'); hilog.error(0x0001, 'ControlPage', `load error: ${e}`); }
  }

  toast(s: string): void { this.msg = s; this.showM = true; if (this.showM) setTimeout(() => this.showM = false, 2000); }

  vibrateAlert(): void {
    try {
      vibrator.startVibration({
        type: 'time',
        duration: 800
      }, {
        id: 0,
        usage: 'alarm'
      });
    } catch (e) {
      hilog.warn(0x0001, 'ControlPage', `vibrate failed: ${e}`);
    }
  }

  dismissSmokeAlert(): void {
    this.showSmokeAlert = false;
    // 关闭弹窗后立即允许下次检测，但加 10 秒冷却防止刷屏
    this.smokeAlerted = false;
    if (this.smokeCooldown !== -1) clearTimeout(this.smokeCooldown);
    this.smokeCooldown = setTimeout(() => {
      this.smokeCooldown = -1;
    }, 10000);
  }

  // ---- 灯光 ----
  async toggleLight(): Promise<void> {
    const newVal = !this.lightOn;
    this.lightOn = newVal;
    this.pendingLight = newVal ? 'ON' : 'OFF';
    this.cmdTime = Date.now();
    this.toast(newVal ? '灯已开' : '灯已关');
    try { await sendCommandEx('light_control', { onoff: newVal ? 'ON' : 'OFF' } as CmdParams); }
    catch (e) { this.lightOn = !newVal; this.pendingLight = ''; this.toast('失败'); }
  }
  async setB(v: number): Promise<void> { this.bright = v; /* light_brightness 不在设备协议中，仅本地 UI */ }

  // ---- 风扇 ----
  async setFan(m: string): Promise<void> {
    const prev = this.fanMode;
    this.fanMode = m;
    const lb: Record<string,string>={'AUTO':'自动','MANUAL_ON':'已开','MANUAL_OFF':'已关'};
    this.toast('风扇：'+lb[m]);
    try { await sendCommandEx('fan_control', { mode: m } as CmdParams); }
    catch (e) { this.fanMode = prev; this.toast('失败'); }
  }

  // ---- 自动 ----
  async toggleAL(): Promise<void> {
    const newVal = !this.autoLight;
    this.autoLight = newVal;
    this.pendingAutoLight = newVal ? 'ON' : 'OFF';
    this.cmdTime = Date.now();
    try { await sendCommandEx('auto_light', { onoff: newVal ? 'ON' : 'OFF' } as CmdParams); } catch (e) { this.autoLight = !newVal; this.pendingAutoLight = ''; }
  }
  async toggleAF(): Promise<void> {
    const newVal = !this.autoFan;
    this.autoFan = newVal;
    this.pendingAutoFan = newVal ? 'ON' : 'OFF';
    this.cmdTime = Date.now();
    try { await sendCommandEx('auto_fan', { onoff: newVal ? 'ON' : 'OFF' } as CmdParams); } catch (e) { this.autoFan = !newVal; this.pendingAutoFan = ''; }
  }

  // ---- 场景 ----
  async scene(m: string): Promise<void> {
    try { await sendCommandEx('scene_mode', { scene: m } as CmdParams); const lb: Record<string,string>={'STUDY':'学习','READ':'阅读','REST':'休息'}; this.toast('已切换：'+lb[m]); } catch (e) { this.toast('失败'); }
  }
  async silence(): Promise<void> { try { await sendCommandEx('beep_silence', {} as CmdParams); this.toast('已静音'); } catch (e) {} }

  build() {
    Stack() {
      Column() {
        Row() { Text('智能书桌').fontSize(20).fontWeight(FontWeight.Bold).fontColor('#fff') }.width('100%').padding(20).backgroundColor(Blue)

        Scroll() {
          Column({ space: 12 }) {
            // ===== 实时数据 =====
            Row() {
              Column({ space: 4 }) { Text('🌡️').fontSize(20); Text(this.temp).fontSize(14).fontWeight(FontWeight.Bold).fontColor('#263238'); Text('温度').fontSize(10).fontColor('#90A4AE') }.width('30%').padding({ top: 10, bottom: 10 }).backgroundColor('#fff').borderRadius(12).alignItems(HorizontalAlign.Center)
              Column({ space: 4 }) { Text('💧').fontSize(20); Text(this.humi).fontSize(14).fontWeight(FontWeight.Bold).fontColor('#263238'); Text('湿度').fontSize(10).fontColor('#90A4AE') }.width('30%').padding({ top: 10, bottom: 10 }).backgroundColor('#fff').borderRadius(12).alignItems(HorizontalAlign.Center)
              Column({ space: 4 }) { Text('☀️').fontSize(20); Text(this.lux).fontSize(14).fontWeight(FontWeight.Bold).fontColor('#263238'); Text('光照').fontSize(10).fontColor('#90A4AE') }.width('30%').padding({ top: 10, bottom: 10 }).backgroundColor('#fff').borderRadius(12).alignItems(HorizontalAlign.Center)
            }.width('100%').justifyContent(FlexAlign.SpaceEvenly)

            // ===== 灯光 =====
            Column({ space: 8 }) {
              Row() { Text('灯光').fontSize(15).fontWeight(FontWeight.Medium).fontColor('#37474F'); Blank(); Button(this.lightOn ? '🟢 已开' : '⚫ 已关').fontSize(13).height(32).backgroundColor(this.lightOn ? '#E8F5E9' : '#F5F5F5').fontColor(this.lightOn ? '#2E7D32' : '#999').borderRadius(8).onClick(() => this.toggleLight()) }
              Row() { Text('亮度').fontSize(12).fontColor('#90A4AE'); Blank(); Text(`${this.bright}%`).fontSize(12).fontColor(Blue) }
              Slider({ value: this.bright, min: 0, max: 100, step: 1 }).width('100%').height(36).onChange((v: number) => this.setB(v))
            }.width('100%').padding(14).backgroundColor('#fff').borderRadius(14).shadow({ radius: 4, color: '#0c000000', offsetX: 0, offsetY: 1 })

            // ===== 升降 =====
            Column({ space: 8 }) {
              Text('桌面升降').fontSize(15).fontWeight(FontWeight.Medium).fontColor('#37474F')
              Row({ space: 8 }) {
                Button('↑ 上升').fontSize(15).height(46).layoutWeight(1).borderRadius(12).backgroundColor(Blue).fontColor('#fff')
                  .onClick(() => { sendCommandEx('lift_control', { onoff: 'ON' } as CmdParams); })
                Button('⏹ 停止').fontSize(15).height(46).layoutWeight(1).borderRadius(12).backgroundColor(Red).fontColor('#fff')
                  .onClick(() => { sendCommandEx('lift_control', { onoff: 'OFF' } as CmdParams); })
                Button('↓ 下降').fontSize(15).height(46).layoutWeight(1).borderRadius(12).backgroundColor(Blue).fontColor('#fff')
                  .onClick(() => { sendCommandEx('lift_control', { onoff: 'DOWN' } as CmdParams); })
              }.width('100%')
            }.width('100%').padding(14).backgroundColor('#fff').borderRadius(14).shadow({ radius: 4, color: '#0c000000', offsetX: 0, offsetY: 1 })

            // ===== 风扇 =====
            Column({ space: 8 }) {
              Text('风扇').fontSize(15).fontWeight(FontWeight.Medium).fontColor('#37474F')
              Row({ space: 6 }) {
                Button('自动').fontSize(13).height(38).layoutWeight(1).borderRadius(10).backgroundColor(this.fanMode==='AUTO'?'#6BCB77':'#ECEFF1').fontColor(this.fanMode==='AUTO'?'#fff':'#546E7A').onClick(() => this.setFan('AUTO'))
                Button('✅ 开').fontSize(13).height(38).layoutWeight(1).borderRadius(10).backgroundColor(this.fanMode==='MANUAL_ON'?Blue:'#ECEFF1').fontColor(this.fanMode==='MANUAL_ON'?'#fff':'#546E7A').onClick(() => this.setFan('MANUAL_ON'))
                Button('❌ 关').fontSize(13).height(38).layoutWeight(1).borderRadius(10).backgroundColor(this.fanMode==='MANUAL_OFF'?'#90A4AE':'#ECEFF1').fontColor(this.fanMode==='MANUAL_OFF'?'#fff':'#546E7A').onClick(() => this.setFan('MANUAL_OFF'))
              }.width('100%')
            }.width('100%').padding(14).backgroundColor('#fff').borderRadius(14).shadow({ radius: 4, color: '#0c000000', offsetX: 0, offsetY: 1 })

            // ===== 自动 =====
            Column({ space: 6 }) {
              Row() { Text('自动调光').fontSize(14).fontColor('#37474F').layoutWeight(1); Button(this.autoLight ? '🟢 开' : '⚫ 关').fontSize(12).height(30).backgroundColor(this.autoLight ? '#E8F5E9' : '#F5F5F5').fontColor(this.autoLight ? '#2E7D32' : '#999').borderRadius(8).onClick(() => this.toggleAL()) }
              Divider().color('#ECEFF1')
              Row() { Text('自动风扇').fontSize(14).fontColor('#37474F').layoutWeight(1); Button(this.autoFan ? '🟢 开' : '⚫ 关').fontSize(12).height(30).backgroundColor(this.autoFan ? '#E8F5E9' : '#F5F5F5').fontColor(this.autoFan ? '#2E7D32' : '#999').borderRadius(8).onClick(() => this.toggleAF()) }
            }.width('100%').padding(14).backgroundColor('#fff').borderRadius(14).shadow({ radius: 4, color: '#0c000000', offsetX: 0, offsetY: 1 })

            // ===== 场景 =====
            Column({ space: 8 }) {
              Text('场景模式').fontSize(15).fontWeight(FontWeight.Medium).fontColor('#37474F')
              Row({ space: 8 }) {
                Column({ space: 2 }) { Text('📚').fontSize(22); Text('学习').fontSize(11).fontColor('#37474F') }.layoutWeight(1).height(54).backgroundColor('#fff').borderRadius(12).border({ width: 1.5, color: Blue }).justifyContent(FlexAlign.Center).onClick(() => this.scene('STUDY'))
                Column({ space: 2 }) { Text('📖').fontSize(22); Text('阅读').fontSize(11).fontColor('#37474F') }.layoutWeight(1).height(54).backgroundColor('#fff').borderRadius(12).border({ width: 1.5, color: '#FF8C42' }).justifyContent(FlexAlign.Center).onClick(() => this.scene('READ'))
                Column({ space: 2 }) { Text('😴').fontSize(22); Text('休息').fontSize(11).fontColor('#37474F') }.layoutWeight(1).height(54).backgroundColor('#fff').borderRadius(12).border({ width: 1.5, color: '#6BCB77' }).justifyContent(FlexAlign.Center).onClick(() => this.scene('REST'))
              }.width('100%')
            }.width('100%').padding(14).backgroundColor('#fff').borderRadius(14).shadow({ radius: 4, color: '#0c000000', offsetX: 0, offsetY: 1 })

            // ===== 静音 =====
            Button('一键静音').fontSize(14).height(42).width('100%').borderRadius(12).backgroundColor(Red).fontColor('#fff').onClick(() => this.silence())

            Blank().height(16)
          }.width('100%').padding({ left: 14, right: 14 })
        }.layoutWeight(1).scrollBar(BarState.Off).backgroundColor(Bg)
      }.width('100%').height('100%')

      if (this.showM) {
        Column() { Text(this.msg).fontSize(14).fontColor('#fff').padding({ left: 18, right: 18, top: 10, bottom: 10 }).backgroundColor('#99000000').borderRadius(20) }
        .width('100%').position({ bottom: 100 }).alignItems(HorizontalAlign.Center)
      }

      // 有害气体超标弹窗
      if (this.showSmokeAlert) {
        Column() {
          Column() {
            Text('⚠️ 有害气体超标').fontSize(20).fontWeight(FontWeight.Bold).fontColor('#fff')
            Text(`当前浓度: ${this.smokePPM} PPM`).fontSize(15).fontColor('#FFCCCB').margin({ top: 10 })
            Text(`安全阈值: ${SMOKE_THRESHOLD} PPM`).fontSize(13).fontColor('#FFCCCB').opacity(0.8).margin({ top: 4 })
            Text('请立即开窗通风并检查环境！').fontSize(14).fontColor('#fff').margin({ top: 12 })
            Button('我知道啦').fontSize(15).height(42).width('100%').backgroundColor('#fff').fontColor('#E85D75').borderRadius(10).margin({ top: 18 })
              .onClick(() => { this.dismissSmokeAlert(); })
          }.width('82%').padding(24).backgroundColor('#E85D75').borderRadius(18).shadow({ radius: 20, color: '#40000000', offsetX: 0, offsetY: 8 })
        }.width('100%').height('100%').justifyContent(FlexAlign.Center).backgroundColor('#66000000')
        .position({ x: 0, y: 0 })
        .onClick(() => { this.dismissSmokeAlert(); })
      }
    }.width('100%').height('100%')
  }
}
