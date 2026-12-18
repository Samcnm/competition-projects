/**
 * 设置页
 */
import { sendCommandEx, CmdParams } from '../service/IotdaService';

@Entry
@Component
struct SettingsPage {
  @State fanTemp: number = 28;
  @State lightLow: number = 200;
  @State smokeAlarm: number = 500;
  @State sedentaryTime: number = 45;
  @State fatigueAlert: boolean = true;
  @State dailyReport: boolean = true;
  @State watchMode: boolean = false;
  @State sensitivity: string = 'medium';

  async onFanTemp(v: number): Promise<void> {
    this.fanTemp = v;
    try { const p: CmdParams = { value: v }; await sendCommandEx('set_fan_temp', p); } catch (e) {}
  }
  async onLightLow(v: number): Promise<void> {
    this.lightLow = v;
    // set_light_low 不在设备协议中，仅本地 UI
  }
  async onSmoke(v: number): Promise<void> {
    this.smokeAlarm = v;
    try { const p: CmdParams = { value: v }; await sendCommandEx('set_smoke_alarm', p); } catch (e) {}
  }
  async onSedentary(v: number): Promise<void> {
    this.sedentaryTime = v;
    try { const p: CmdParams = { value: v }; await sendCommandEx('set_sedentary_time', p); } catch (e) {}
  }

  build() {
    Column() {
      Row() { Text('设置').fontSize(22).fontWeight(FontWeight.Bold).fontColor('#FFFFFF') }
      .width('100%').height(56).backgroundColor('#007AFF').justifyContent(FlexAlign.Center)

      Scroll() {
        Column({ space: 14 }) {
          Text('阈值配置').fontSize(16).fontWeight(FontWeight.Medium).fontColor('#333').width('100%').padding({ left: 16, top: 16 })

          Column({ space: 8 }) {
            Row() { Text('🌡️ 风扇温度阈值').fontSize(14).fontColor('#666'); Blank(); Text(`${this.fanTemp} °C`).fontSize(14).fontWeight(FontWeight.Medium).fontColor('#333') }.width('100%')
            Slider({ value: this.fanTemp, min: 20, max: 40, step: 1 }).width('100%').height(40).onChange((v: number) => { this.onFanTemp(v); })
          }.width('100%').padding(16).backgroundColor('#FFFFFF').borderRadius(12).shadow({ radius: 4, color: '#10000000', offsetX: 0, offsetY: 2 })
          Column({ space: 8 }) {
            Row() { Text('💡 补光亮度阈值').fontSize(14).fontColor('#666'); Blank(); Text(`${this.lightLow} lux`).fontSize(14).fontWeight(FontWeight.Medium).fontColor('#333') }.width('100%')
            Slider({ value: this.lightLow, min: 0, max: 500, step: 1 }).width('100%').height(40).onChange((v: number) => { this.onLightLow(v); })
          }.width('100%').padding(16).backgroundColor('#FFFFFF').borderRadius(12).shadow({ radius: 4, color: '#10000000', offsetX: 0, offsetY: 2 })
          Column({ space: 8 }) {
            Row() { Text('🚨 烟雾报警阈值').fontSize(14).fontColor('#666'); Blank(); Text(`${this.smokeAlarm} ppm`).fontSize(14).fontWeight(FontWeight.Medium).fontColor('#333') }.width('100%')
            Slider({ value: this.smokeAlarm, min: 100, max: 1000, step: 1 }).width('100%').height(40).onChange((v: number) => { this.onSmoke(v); })
          }.width('100%').padding(16).backgroundColor('#FFFFFF').borderRadius(12).shadow({ radius: 4, color: '#10000000', offsetX: 0, offsetY: 2 })
          Column({ space: 8 }) {
            Row() { Text('⏰ 久坐提醒时长').fontSize(14).fontColor('#666'); Blank(); Text(`${this.sedentaryTime} 分钟`).fontSize(14).fontWeight(FontWeight.Medium).fontColor('#333') }.width('100%')
            Slider({ value: this.sedentaryTime, min: 10, max: 90, step: 1 }).width('100%').height(40).onChange((v: number) => { this.onSedentary(v); })
          }.width('100%').padding(16).backgroundColor('#FFFFFF').borderRadius(12).shadow({ radius: 4, color: '#10000000', offsetX: 0, offsetY: 2 })

          Text('AI 设置').fontSize(16).fontWeight(FontWeight.Medium).fontColor('#333').width('100%').padding({ left: 16, top: 8 })

          Column() {
            Row() { Text('🔔 疲劳提醒').fontSize(15).fontColor('#333').layoutWeight(1)
              Toggle({ type: ToggleType.Switch, isOn: this.fatigueAlert }).onChange(() => { this.fatigueAlert = !this.fatigueAlert; })
            }.width('100%').height(48)
            Divider().color('#E5E5EA')
            Row() { Text('📊 每日报告').fontSize(15).fontColor('#333').layoutWeight(1)
              Toggle({ type: ToggleType.Switch, isOn: this.dailyReport }).onChange(() => { this.dailyReport = !this.dailyReport; })
            }.width('100%').height(48)
            Divider().color('#E5E5EA')
            Row() { Text('👀 远程监督').fontSize(15).fontColor('#333').layoutWeight(1)
              Toggle({ type: ToggleType.Switch, isOn: this.watchMode }).onChange(() => { this.watchMode = !this.watchMode; })
            }.width('100%').height(48)
          }.width('100%').padding({ left: 16, right: 16 }).backgroundColor('#FFFFFF').borderRadius(12).shadow({ radius: 4, color: '#10000000', offsetX: 0, offsetY: 2 })

          Column() {
            Text('灵敏度').fontSize(15).fontWeight(FontWeight.Medium).fontColor('#333').width('100%').margin({ bottom: 8 })
            Row({ space: 8 }) {
              Button('低').fontSize(14).height(36).layoutWeight(1).borderRadius(8)
                .backgroundColor(this.sensitivity === 'low' ? '#007AFF' : '#E5E5EA').fontColor(this.sensitivity === 'low' ? '#FFFFFF' : '#333')
                .onClick(() => { this.sensitivity = 'low'; })
              Button('中').fontSize(14).height(36).layoutWeight(1).borderRadius(8)
                .backgroundColor(this.sensitivity === 'medium' ? '#007AFF' : '#E5E5EA').fontColor(this.sensitivity === 'medium' ? '#FFFFFF' : '#333')
                .onClick(() => { this.sensitivity = 'medium'; })
              Button('高').fontSize(14).height(36).layoutWeight(1).borderRadius(8)
                .backgroundColor(this.sensitivity === 'high' ? '#007AFF' : '#E5E5EA').fontColor(this.sensitivity === 'high' ? '#FFFFFF' : '#333')
                .onClick(() => { this.sensitivity = 'high'; })
            }.width('100%')
          }.width('100%').padding(16).backgroundColor('#FFFFFF').borderRadius(12).shadow({ radius: 4, color: '#10000000', offsetX: 0, offsetY: 2 })

          Blank().height(24)
        }.width('100%')
      }.layoutWeight(1).scrollBar(BarState.Off).backgroundColor('#F2F2F7')
    }.width('100%').height('100%')
  }

}
