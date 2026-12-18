/**
 * 远程监督页
 */
import { sendCommandEx, queryDeviceData, CmdParams } from '../service/IotdaEx';
import { DeviceData } from '../models/DeviceData';
import { WatchAlert } from '../models/AiModels';

// 累计计数（退出页面不丢失，跨天自动重置）
let _dazeCount: number = 0;
let _slumpCount: number = 0;
let _prevDazing: boolean = false;
let _prevSlumping: boolean = false;
let _lastDate: string = '';

@Entry
@Component
struct WatchModePage {
  @State childName: string = '张三';
  @State stateText: string = '--';
  @State sittingMin: string = '--';
  @State focusScore: string = '--';
  @State postureState: string = '--';
  @State todayFocus: string = '--';
  @State dazeCount: number = 0;
  @State slumpCount: number = 0;
  @State alerts: WatchAlert[] = [];
  @State toastMsg: string = '';
  @State showToast: boolean = false;
  private timerId: number = -1;

  aboutToAppear(): void { this.refresh(); this.timerId = setInterval(() => { this.refresh(); }, 3000); }
  aboutToDisappear(): void { if (this.timerId !== -1) { clearInterval(this.timerId); } }

  private showMsg(msg: string): void { this.toastMsg = msg; this.showToast = true; setTimeout(() => { this.showToast = false; this.toastMsg = ''; }, 1500); }

  async refresh(): Promise<void> {
    try {
      const d: DeviceData = await queryDeviceData();
      const fs = parseInt(d.focusScore) || 0;
      const inSeat = d.seatState !== '0';
      if (!inSeat) this.stateText = '已离座';
      else if (fs >= 60) this.stateText = '专注学习';
      else if (fs >= 30) this.stateText = '一般';
      else this.stateText = '可能走神';
      this.sittingMin = d.sittingMinutes;
      this.focusScore = d.focusScore;
      this.postureState = !inSeat ? '--' : (d.postureState === 'Normal' ? '正常' : '不良');
      // 每日重置累计计数
      const today: string = new Date().toDateString();
      if (_lastDate !== today) { _lastDate = today; _dazeCount = 0; _slumpCount = 0; _prevDazing = false; _prevSlumping = false; }
      // 状态转移累加
      const isDazing: boolean = inSeat && fs < 30;
      const isSlumping: boolean = inSeat && d.postureState === 'BadPosture';
      if (isDazing && !_prevDazing) _dazeCount++;
      if (isSlumping && !_prevSlumping) _slumpCount++;
      _prevDazing = isDazing; _prevSlumping = isSlumping;
      this.dazeCount = _dazeCount;
      this.slumpCount = _slumpCount;
      this.todayFocus = '--';
      const now = new Date();
      const hm = `${now.getHours().toString().padStart(2, '0')}:${now.getMinutes().toString().padStart(2, '0')}`;
      this.alerts = [];
      if (!inSeat) this.alerts.push({ time: hm, type: '离座' });
      if (inSeat && fs < 30) this.alerts.push({ time: hm, type: '走神' });
    } catch (e) { /* silent */ }
  }

  async sendRemind(): Promise<void> {
    try {
      // 闪灯三次提醒，比单纯开灯更醒目
      const pattern: string[] = ['ON', 'OFF', 'ON', 'OFF', 'ON', 'OFF'];
      for (let i = 0; i < pattern.length; i++) {
        const p: CmdParams = { onoff: pattern[i] };
        await sendCommandEx('light_control', p);
        await new Promise<void>((resolve: (value: void) => void) => setTimeout(resolve, 300));
      }
      this.showMsg('已发送提醒');
    } catch (e) { this.showMsg('发送失败'); }
  }

  build() {
    Stack() {
      Column() {
        Row() { Text('远程监督').fontSize(22).fontWeight(FontWeight.Bold).fontColor('#FFFFFF') }
        .width('100%').height(56).backgroundColor('#007AFF').justifyContent(FlexAlign.Center)

        Scroll() {
          Column({ space: 14 }) {
            // 大卡片
            Column() {
              Text(this.childName).fontSize(22).fontWeight(FontWeight.Bold).fontColor('#333')
              Text(this.stateText).fontSize(28).fontWeight(FontWeight.Bold)
                .fontColor(this.stateText === '专注学习' ? '#34C759' : (this.stateText === '已离座' ? '#FF3B30' : '#FF9500')).margin({ top: 8 })
              Divider().color('#E5E5EA').margin({ top: 12, bottom: 12 })
              Row({ space: 16 }) {
                Column({ space: 4 }) { Text(this.sittingMin + 'min').fontSize(20).fontWeight(FontWeight.Bold).fontColor('#333'); Text('已坐').fontSize(12).fontColor('#999') }.alignItems(HorizontalAlign.Center)
                Column({ space: 4 }) { Text(this.focusScore).fontSize(20).fontWeight(FontWeight.Bold).fontColor('#333'); Text('专注').fontSize(12).fontColor('#999') }.alignItems(HorizontalAlign.Center)
                Column({ space: 4 }) { Text(this.postureState).fontSize(20).fontWeight(FontWeight.Bold).fontColor('#333'); Text('坐姿').fontSize(12).fontColor('#999') }.alignItems(HorizontalAlign.Center)
              }.width('100%').justifyContent(FlexAlign.SpaceAround)
            }.width('100%').padding(20).backgroundColor('#FFFFFF').borderRadius(16)
            .shadow({ radius: 6, color: '#10000000', offsetX: 0, offsetY: 3 })

            // 统计行
            Row({ space: 12 }) {
              Column({ space: 4 }) { Text(this.todayFocus).fontSize(24).fontWeight(FontWeight.Bold).fontColor('#007AFF'); Text('今日专注').fontSize(12).fontColor('#999') }.width('30%').padding({ top: 12, bottom: 12 }).backgroundColor('#FFFFFF').borderRadius(12).alignItems(HorizontalAlign.Center).shadow({ radius: 4, color: '#10000000', offsetX: 0, offsetY: 2 })
              Column({ space: 4 }) { Text(`${this.dazeCount}`).fontSize(24).fontWeight(FontWeight.Bold).fontColor('#FF9500'); Text('走神次数').fontSize(12).fontColor('#999') }.width('30%').padding({ top: 12, bottom: 12 }).backgroundColor('#FFFFFF').borderRadius(12).alignItems(HorizontalAlign.Center).shadow({ radius: 4, color: '#10000000', offsetX: 0, offsetY: 2 })
              Column({ space: 4 }) { Text(`${this.slumpCount}`).fontSize(24).fontWeight(FontWeight.Bold).fontColor('#FF3B30'); Text('趴桌次数').fontSize(12).fontColor('#999') }.width('30%').padding({ top: 12, bottom: 12 }).backgroundColor('#FFFFFF').borderRadius(12).alignItems(HorizontalAlign.Center).shadow({ radius: 4, color: '#10000000', offsetX: 0, offsetY: 2 })
            }.width('100%').justifyContent(FlexAlign.SpaceBetween)

            // 事件
            Column() {
              Text('📋 今日事件').fontSize(16).fontWeight(FontWeight.Medium).fontColor('#333').width('100%').margin({ bottom: 8 })
              if (this.alerts.length === 0) Text('暂无告警').fontSize(14).fontColor('#999').width('100%')
              else {
                ForEach(this.alerts, (alert: WatchAlert) => {
                  Row() { Text(alert.time).fontSize(13).fontColor('#999').margin({ right: 10 }); Text(alert.type).fontSize(14).fontColor('#FF3B30') }.width('100%').height(32)
                })
              }
            }.width('100%').padding(16).backgroundColor('#FFFFFF').borderRadius(12)
            .shadow({ radius: 4, color: '#10000000', offsetX: 0, offsetY: 2 })

            Button('一键提醒（闪灯）').fontSize(16).height(48).width('100%').borderRadius(10)
              .backgroundColor('#FF9500').fontColor('#FFFFFF').onClick(() => { this.sendRemind(); })

            Blank().height(20)
          }.width('100%').padding({ left: 16, right: 16 })
        }.layoutWeight(1).scrollBar(BarState.Off).backgroundColor('#F2F2F7')
      }.width('100%').height('100%')

      if (this.showToast) {
        Column() { Text(this.toastMsg).fontSize(14).fontColor('#FFFFFF').padding({ left: 20, right: 20, top: 10, bottom: 10 }).backgroundColor('#CC000000').borderRadius(20) }
        .width('100%').position({ bottom: 120 }).alignItems(HorizontalAlign.Center)
      }
    }.width('100%').height('100%')
  }

}
