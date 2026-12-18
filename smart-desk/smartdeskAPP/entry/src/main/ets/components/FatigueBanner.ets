import { assessFatigue, FatigueResult } from '../service/AiEngine';
import { DataPoint, Sensitivity } from '../models/AiModels';

@Component
export struct FatigueBanner {
  @Prop sensitivity: Sensitivity = 'medium';
  @Prop recentData: DataPoint[] = [];
  @State result: FatigueResult | null = null;
  @State visible: boolean = true;

  aboutToAppear(): void { this.evaluate(); }
  evaluate(): void { if (this.recentData.length > 0) this.result = assessFatigue(this.recentData, this.sensitivity); }

  build() {
    if (this.result && this.result.level !== 'normal' && this.visible) {
      Row() {
        Column().width(4).height('100%').backgroundColor(this.result.level === 'extreme' ? '#FF3B30' : '#FF9500')
        Column() {
          Text(this.result.level === 'extreme' ? '⚠️ 极度疲劳' : '⚡ 有点累了').fontSize(15).fontWeight(FontWeight.Bold).fontColor(this.result.level === 'extreme' ? '#FF3B30' : '#FF9500')
          Text(this.result.suggestion).fontSize(13).fontColor('#666').margin({ top: 4 })
        }.alignItems(HorizontalAlign.Start).layoutWeight(1).padding({ left: 12, top: 8, bottom: 8 })
        Button('✕').fontSize(14).backgroundColor(Color.Transparent).fontColor('#999').width(32).height(32).onClick(() => { this.visible = false; })
      }.width('100%').height(60).backgroundColor('#FFFFFF').borderRadius(10).margin({ left: 16, right: 16, top: 8, bottom: 4 }).shadow({ radius: 4, color: '#10000000', offsetX: 0, offsetY: 2 })
    }
  }
}
