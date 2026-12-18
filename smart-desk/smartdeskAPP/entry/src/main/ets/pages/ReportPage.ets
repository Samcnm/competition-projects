import { http } from '@kit.NetworkKit';
import { queryDeviceShadow, SensorData } from '../service/IotdaService';
import { generateReport, findGoldenHours } from '../service/AiEngine';
import { DataPoint, HourlyScore, GoldenHour } from '../models/AiModels';
import { FocusLineChart, PostureDonutChart, WeeklyBarChart, computeWeekSummary, DaySummary } from '../components/ChartComponents';

const API = 'http://10.0.2.2:3000';
const history: DataPoint[] = [];
let cachedToday: DataPoint[] = [];
let cachedYesterday: DataPoint[] = [];
let cachedWeek: DataPoint[] = [];

@Entry
@Component
struct ReportPage {
  @State totalFocus: number = 0;
  @State yesterdayDiff: number = 0;
  @State headDown: number = 0;
  @State sedentaryCount: number = 0;
  @State bestWin: string = '';
  @State bestWinScore: number = 0;
  @State normalPct: number = 0;
  @State badPct: number = 0;
  @State unseatedPct: number = 0;
  @State suggestions: string[] = [];
  @State goldenTop3: GoldenHour[] = [];
  @State hourlyList: HourlyScore[] = [];
  @State recText: string = '';
  @State summary: string = '';
  @State aiLoading: boolean = false;
  @State aiGenerated: boolean = false;
  @State loaded: boolean = false;
  @State weekSummary: DaySummary[] = [];
  @State chartDayData: DataPoint[] = [];

  aboutToAppear(): void { this.load(); }

  async load(): Promise<void> {
    // 1. 从后端加载历史数据
    try {
      const r = http.createHttp();
      const resp = await r.request(`${API}/api/report/history`, {
        method: http.RequestMethod.GET,
        expectDataType: http.HttpDataType.STRING,
        connectTimeout: 5000,
        readTimeout: 5000
      });
      if (resp.responseCode === 200) {
        const obj = JSON.parse(resp.result as string) as Record<string, Object>;
        const remoteData = obj['data'] as DataPoint[];
        if (remoteData && remoteData.length > 0) {
          history.push(...remoteData);
        }
      }
      r.destroy();
    } catch (e) {}

    // 2. 采集当前设备数据点
    try {
      const d: SensorData = await queryDeviceShadow();
      const focusScore = parseFloat(d.focusScore) || 0;
      const headPitch = parseFloat(d.headPitch) || 0;
      const sittingMinutes = parseFloat(d.sittingMinutes) || 0;
      const postureState = d.postureState !== '--' ? d.postureState : 'Normal';
      const point: DataPoint = {
        timestamp: Date.now(),
        focusScore,
        headPitch,
        sittingMinutes,
        illumination: parseFloat(d.illumination) || 200,
        postureState
      };
      history.push(point);
      if (history.length > 5000) history.splice(0, 1000);

      // 3. 同步到后端保存
      try {
        const r2 = http.createHttp();
        await r2.request(`${API}/api/report/history`, {
          method: http.RequestMethod.POST,
          header: { 'Content-Type': 'application/json;charset=utf-8' },
          extraData: JSON.stringify({ points: [point] }),
          expectDataType: http.HttpDataType.STRING,
          connectTimeout: 5000,
          readTimeout: 5000
        });
        r2.destroy();
      } catch (e) {}
    } catch (e) {}

    if (history.length < 5) {
      this.mockData();
      try {
        const r3 = http.createHttp();
        await r3.request(`${API}/api/report/history`, {
          method: http.RequestMethod.POST,
          header: { 'Content-Type': 'application/json;charset=utf-8' },
          extraData: JSON.stringify({ points: history }),
          expectDataType: http.HttpDataType.STRING,
          connectTimeout: 5000,
          readTimeout: 5000
        });
        r3.destroy();
      } catch (e) {}
    }

    const todayStr = new Date().toDateString();
    const y = new Date(); y.setDate(y.getDate() - 1);
    const today = history.filter(d => new Date(d.timestamp).toDateString() === todayStr);
    const yesterday = history.filter(d => new Date(d.timestamp).toDateString() === y.toDateString());
    const week = history.filter(d => Date.now() - d.timestamp <= 7 * 86400000);
    const rep = generateReport(today.length > 0 ? today : history.slice(-200), yesterday);
    const gh = findGoldenHours(week.length > 0 ? week : history);
    this.totalFocus = rep.totalFocusMinutes; this.yesterdayDiff = rep.yesterdayDiff; this.headDown = rep.headDownMinutes; this.sedentaryCount = rep.sedentaryExceedCount;
    this.bestWin = `${rep.bestWindow.startHour}:00 - ${rep.bestWindow.startHour + 2}:00`; this.bestWinScore = rep.bestWindow.avgScore;
    this.normalPct = rep.postureBreakdown.normal; this.badPct = rep.postureBreakdown.badPosture; this.unseatedPct = rep.postureBreakdown.unseated;
    this.suggestions = rep.suggestions; this.goldenTop3 = gh.top3; this.hourlyList = rep.hourlyScores; this.recText = gh.recommendation;
    cachedToday = today; cachedYesterday = yesterday; cachedWeek = week;
    this.chartDayData = today.length > 0 ? today : history.slice(-200);
    this.weekSummary = computeWeekSummary(week.length > 0 ? week : history);
    this.loaded = true;
  }

  mockData(): void {
    const now = Date.now();
    const hours = [8, 9, 10, 11, 13, 14, 15, 16, 19, 21];
    for (let i = 0; i < hours.length; i++) {
      history.push({
        timestamp: now - (22 - hours[i]) * 3600000,
        focusScore: 40 + Math.floor(Math.random() * 40),
        headPitch: -12 + Math.floor(Math.random() * 18),
        sittingMinutes: 15 + Math.floor(Math.random() * 35),
        illumination: 150 + Math.floor(Math.random() * 250),
        postureState: Math.random() > 0.8 ? (Math.random() > 0.5 ? 'BadPosture' : 'Unseated') : 'Normal'
      });
    }
  }

  async generateAi(): Promise<void> {
    this.aiLoading = true;
    try {
      const r = http.createHttp();
      const resp = await r.request(`${API}/api/report/analyze`, {
        method: http.RequestMethod.POST,
        header: { 'Content-Type': 'application/json;charset=utf-8' },
        extraData: JSON.stringify({ today: cachedToday, yesterday: cachedYesterday, week: cachedWeek }),
        expectDataType: http.HttpDataType.STRING,
        connectTimeout: 10000,
        readTimeout: 10000
      });
      if (resp.responseCode === 200) {
        const obj = JSON.parse(resp.result as string) as Record<string, Object>;
        const data = obj['data'] as Record<string, Object>;
        if (data) {
          const aiList = data['suggestions'] as string[];
          if (aiList && aiList.length > 0) this.suggestions = aiList;
          const aiSummary = data['summary'] as string;
          if (aiSummary) this.summary = aiSummary;
        }
      }
      r.destroy();
      this.aiGenerated = true;
    } catch (e) {}
    this.aiLoading = false;
  }

  build() {
    Column() {
      Row() { Text('学习报告').fontSize(20).fontWeight(FontWeight.Bold).fontColor('#FFFFFF') }.width('100%').padding(20).backgroundColor('#5B9BD5')
      if (!this.loaded) {
        Column() { Text('📊').fontSize(40); Text('加载中...').fontSize(14).fontColor('#999').margin({ top: 8 }) }.width('100%').layoutWeight(1).justifyContent(FlexAlign.Center).backgroundColor('#F0F4F8')
      } else {
        Scroll() {
          Column({ space: 12 }) {
            Row({ space: 10 }) {
              Column({ space: 2 }) { Text('📊').fontSize(20); Text(`${this.totalFocus}min`).fontSize(22).fontWeight(FontWeight.Bold).fontColor('#5B9BD5'); Text('累计专注').fontSize(11).fontColor('#999') }.width('48%').padding(16).backgroundColor('#fff').borderRadius(14).alignItems(HorizontalAlign.Center)
              Column({ space: 2 }) { Text('📈').fontSize(20); Text(`${this.yesterdayDiff >= 0 ? '+' : ''}${this.yesterdayDiff}min`).fontSize(22).fontWeight(FontWeight.Bold).fontColor(this.yesterdayDiff >= 0 ? '#6BCB77' : '#FF3B30'); Text('较昨日').fontSize(11).fontColor('#999') }.width('48%').padding(16).backgroundColor('#fff').borderRadius(14).alignItems(HorizontalAlign.Center)
            }.width('100%').justifyContent(FlexAlign.SpaceEvenly)
            Column() {
              Text('🏆 黄金时段').fontSize(14).fontWeight(FontWeight.Medium).fontColor('#555').width('100%').margin({ bottom: 6 })
              Row({ space: 6 }) { ForEach(this.goldenTop3, (item: GoldenHour, idx: number) => { Text(`${item.startHour}:00`).fontSize(13).fontColor('#fff').padding({ left: 10, right: 10, top: 4, bottom: 4 }).backgroundColor(idx===0?'#FFD700':(idx===1?'#C0C0C0':'#CD7F32')).borderRadius(12) }) }.width('100%').justifyContent(FlexAlign.Center)
              if (this.recText !== '') Text(this.recText).fontSize(12).fontColor('#78909C').margin({ top: 4 })
            }.width('100%').padding(14).backgroundColor('#fff').borderRadius(14)
            Column() {
              Text('📈 时段曲线').fontSize(14).fontWeight(FontWeight.Medium).fontColor('#555').width('100%').margin({ bottom: 6 })
              Row() { ForEach(this.hourlyList, (item: HourlyScore) => { Column({ space: 2 }) { Text(`${item.avgScore}`).fontSize(9).fontColor('#5B9BD5'); Column().width(7).height(Math.max(2, item.avgScore * 1.2)).backgroundColor(item.avgScore>=60?'#6BCB77':(item.avgScore>=30?'#FF8C42':'#FF3B30')).borderRadius(4); Text(`${item.hour}`).fontSize(8).fontColor('#999') }.alignItems(HorizontalAlign.Center) }) }.width('100%').justifyContent(FlexAlign.Start).alignItems(VerticalAlign.Bottom)
            }.width('100%').padding(14).backgroundColor('#fff').borderRadius(14)
            Row({ space: 10 }) {
              Column({ space: 4 }) { Text('🧍 坐姿').fontSize(12).fontColor('#999'); Text(`正常 ${this.normalPct}%`).fontSize(13).fontColor('#6BCB77'); Text(`不良 ${this.badPct}%`).fontSize(13).fontColor('#FF8C42'); Text(`离座 ${this.unseatedPct}%`).fontSize(13).fontColor('#FF3B30') }.width('48%').padding(14).backgroundColor('#fff').borderRadius(14)
              Column({ space: 4 }) { Text('📋 统计').fontSize(12).fontColor('#999'); Text(`低头 ${this.headDown}min`).fontSize(13).fontColor('#555'); Text(`久坐超 ${this.sedentaryCount}次`).fontSize(13).fontColor('#555'); Text(`最佳 ${this.bestWin}`).fontSize(12).fontColor('#5B9BD5') }.width('48%').padding(14).backgroundColor('#fff').borderRadius(14)
            }.width('100%').justifyContent(FlexAlign.SpaceEvenly)
            if (!this.aiGenerated) {
              Column() {
                Text('💡 AI 深度分析').fontSize(14).fontWeight(FontWeight.Medium).fontColor('#555').width('100%').margin({ bottom: 8 })
                Text('基于今日学习数据，千问 AI 将生成个性化建议和总结').fontSize(12).fontColor('#999').width('100%').margin({ bottom: 10 })
                Button(this.aiLoading ? '⏳ 分析中...' : '🤖 生成 AI 分析')
                  .fontSize(14).height(42).width('100%').borderRadius(10)
                  .backgroundColor(this.aiLoading ? '#B0BEC5' : '#5B9BD5').fontColor('#fff')
                  .enabled(!this.aiLoading)
                  .onClick(() => { this.generateAi(); })
              }.width('100%').padding(14).backgroundColor('#fff').borderRadius(14)
            }
            if (this.aiGenerated) {
              Column() {
                Text('💡 AI 建议').fontSize(14).fontWeight(FontWeight.Medium).fontColor('#555').width('100%').margin({ bottom: 4 })
                ForEach(this.suggestions, (s: string) => { Row() { Text('•').fontSize(12).fontColor('#5B9BD5').margin({ right: 6 }); Text(s).fontSize(13).fontColor('#555').layoutWeight(1) }.width('100%').margin({ top: 3 }) })
              }.width('100%').padding(14).backgroundColor('#fff').borderRadius(14)
            }
            if (this.summary !== '') {
              Column() {
                Text('📝 今日总结').fontSize(14).fontWeight(FontWeight.Medium).fontColor('#555').width('100%').margin({ bottom: 8 })
                Text(this.summary).fontSize(14).fontColor('#4A4A4A').lineHeight(22).width('100%')
              }.width('100%').padding(16).backgroundColor('#FFFDF5').borderRadius(14).border({ width: 1, color: '#F0E8C8' })
            }
            // ---- 趋势图表 ----
            Column() {
              Text('📈 专注趋势').fontSize(14).fontWeight(FontWeight.Medium).fontColor('#555').width('100%').margin({ bottom: 6 })
              FocusLineChart({ data: this.chartDayData })
            }.width('100%').padding(14).backgroundColor('#fff').borderRadius(14)

            // 坐姿环形图
            Row({ space: 12 }) {
              Column() {
                Text('🧍 坐姿分布').fontSize(14).fontWeight(FontWeight.Medium).fontColor('#555').width('100%').margin({ bottom: 8 })
                PostureDonutChart({ normalPct: this.normalPct, badPct: this.badPct, unseatedPct: this.unseatedPct })
              }.layoutWeight(1).padding(14).backgroundColor('#fff').borderRadius(14).alignItems(HorizontalAlign.Center)

              Column({ space: 8 }) {
                Column({ space: 2 }) {
                  Row({ space: 6 }) { Circle({ width: 8, height: 8 }).fill('#6BCB77'); Text('正常').fontSize(12).fontColor('#555') }
                  Text(`${this.normalPct}%`).fontSize(18).fontWeight(FontWeight.Medium).fontColor('#333').margin({ left: 14 })
                }.width('100%').alignItems(HorizontalAlign.Start)
                Column({ space: 2 }) {
                  Row({ space: 6 }) { Circle({ width: 8, height: 8 }).fill('#FF8C42'); Text('不良').fontSize(12).fontColor('#555') }
                  Text(`${this.badPct}%`).fontSize(18).fontWeight(FontWeight.Medium).fontColor('#333').margin({ left: 14 })
                }.width('100%').alignItems(HorizontalAlign.Start)
                Column({ space: 2 }) {
                  Row({ space: 6 }) { Circle({ width: 8, height: 8 }).fill('#FF3B30'); Text('离座').fontSize(12).fontColor('#555') }
                  Text(`${this.unseatedPct}%`).fontSize(18).fontWeight(FontWeight.Medium).fontColor('#333').margin({ left: 14 })
                }.width('100%').alignItems(HorizontalAlign.Start)
              }.layoutWeight(1).padding(14).backgroundColor('#fff').borderRadius(14)
            }.width('100%')

            // 7 日柱状图
            Column() {
              Text('📊 7日专注趋势').fontSize(14).fontWeight(FontWeight.Medium).fontColor('#555').width('100%').margin({ bottom: 6 })
              WeeklyBarChart({ weekData: this.weekSummary })
            }.width('100%').padding(14).backgroundColor('#fff').borderRadius(14)

            Blank().height(20)
          }.width('100%').padding({ left: 16, right: 16, top: 12 })
        }.layoutWeight(1).scrollBar(BarState.Off).backgroundColor('#F0F4F8')
      }
    }.width('100%').height('100%')
  }
}
