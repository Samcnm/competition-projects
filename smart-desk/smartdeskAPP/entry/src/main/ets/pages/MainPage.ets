import { router } from '@kit.ArkUI';
import { queryDeviceOnline } from '../service/IotdaService';
import { fetchWeather, WeatherData } from '../service/WeatherService';
import { getLoginState, clearLoginState, getAvatar, saveAvatar } from '../utils/StorageHelper';

const Blue = '#5B9BD5';
const Warm: [string, number][] = [['#E8D5C0', 0.0], ['#F2E5D6', 0.3], ['#D5C4B0', 0.7], ['#C9B8A4', 1.0]];

interface BannerItem {
  title: string;
  subtitle: string;
  emoji: string;
  bg: string[];
  image?: Resource;  // 放图片后自动替换渐变背景
}

@Entry
@Component
struct MainPage {
  @State tab: number = 0;
  @State weather: WeatherData = { temp: '--', text: '--', icon: '🌤️' };
  @State online: boolean = false;
  @State dateFull: string = '';
  @State tip: string = '欢迎使用星之空间，愿每一天都充实而温暖。';
  @State nickname: string = '';
  @State phoneNumber: string = '';
  @State avatarIdx: number = 0;
  @State showPicker: boolean = false;
  private avatarColors: string[] = ['#5B9BD5', '#6BCB77', '#FF8C42', '#E85D75', '#9B59B6', '#1ABC9C', '#F39C12', '#3498DB'];
  private avatarColor: string = '#5B9BD5';
  // 自定义图片头像：放图片到 media 目录后添加 $r('app.media.文件名')
  @State customAvatars: Resource[] = [
    $r('app.media.face1'),
    $r('app.media.face2'),
    $r('app.media.face3'),
    $r('app.media.face4'),
  ];
  private timer: number = -1;

  private tips: Record<string, string[]> = {
    'sunny': ['窗外阳光正好，起身走走，给眼睛和脊椎放个小假吧。','晴空万里，久坐不如晒晒太阳，回来思路会更清晰。','光线正好，伸个懒腰去阳台站一会儿，心情会亮起来。','这么好的天气，出门遛一圈，灵感往往在路上。','阳光不燥，微风刚好，趁休息走走比多坐一小时更值。','晴天是自然的奖励，别辜负它，出门透口气再继续。','坐久了腿会抗议，出去走走，让血液重新流动起来。','今日晴好，适合把水杯加满，顺便在窗边站五分钟。','阳光是免费的能量饮料，晒十分钟比喝咖啡还提神。','窗外明亮，起身活动一下肩膀，学习效率会更高。','晴日短暂，别让椅子困住你，哪怕只是楼下走一圈。','好天气就该有好习惯，每坐一小时起来活动五分钟。','阳光洒进来的时候，最适合放下笔去感受一下自然。','这么好的天，把窗户打开，深呼吸三次再继续学习。','晴天适合专注，也适合散步，二者交替才是最佳节奏。'],
    'cloudy': ['云层柔和，光线稳定，正是一段高效专注的好时光。','多云的日子不急不躁，适合沉下心来处理重要任务。','天空虽不耀眼，但恰是伏案学习最舒服的光线。','累了就走到窗边看看云，让眼睛和大脑同步放松。','云淡风轻，节奏刚好，保持这份专注力继续向前。','多云天气光线柔和，对眼睛友好，适合长时间阅读。','窗外云卷云舒，坐久了不妨去看看云的形状变化。','这样的天气不冷不热，是上天给学习者最好的馈赠。','云层遮住了烈日，却遮不住你专注的光芒。','累了就起来倒杯茶，站在窗边看一会儿天空再坐下。','多云的日子特别适合列个计划，一项一项慢慢完成。','光线均匀不刺眼，今天的学习状态应该很在线。','天空是柔软的灰白色调，心情也该像云一样舒展。','专注到疲惫时，抬头看看云，放空五分钟再继续。','云朵在窗外陪你学习，累了就和它们对视一会儿吧。'],
    'overcast': ['天色虽暗，心要明亮，这样的天气最适合静心阅读。','阴天自带安静气质，翻开那本一直想读的书吧。','光线温柔，适合放慢节奏，认真思考一些深刻的事。','阴天的沉稳氛围，恰是深度思考最好的背景色。','天色沉沉，内心澄明，安坐书桌前享受静谧时光。','阴天不扰人，泡杯热茶，翻开书本就是最好的午后。','安静的阴天，适合把手机放一旁，和自己独处一会儿。','阴天的光线让心安静下来，适合慢慢读一本好书。','不必追逐阳光，阴天自有一种让人沉静的温柔力量。','天色虽灰，精神要亮，专注做一件事做到极致。','这样的天气适合反思和复盘，把思路整理得更清晰。','阴天是最好的学习背景音，安静、沉稳、不打扰。','心情不被天气左右，翻开书页，你就是自己的太阳。','阴天适合慢慢来，不急不赶，把每个细节做到位。','窗外天色柔暗，屋内灯光明亮，正是思考的好时候。'],
    'rain': ['窗外雨声是最好的白噪音，此刻伏案效率翻倍。','雨天人自然沉静，把门关上，世界只剩你和书桌。','听雨学习是种享受，让雨声陪你度过专注的时光。','雨打在窗上，节奏刚刚好，安心坐下完成今天的任务。','外面下雨，屋里温暖干燥，这是最适合伏案的日子。','雨声淅沥，思绪清晰，把最难的知识点放在现在啃。','这样的天气不想出门？那就在书桌前创造一片天地。','雨水洗净城市，你正好静下心来梳理自己的知识体系。','听着雨声码字或解题，是雨天独有的浪漫和专注。','雨天不必赶时间，慢慢来，把每一步都走扎实。','雨天的安全感最适合沉浸式学习，一杯热茶一本书。','外面湿冷，屋内灯暖，安坐桌前就是最好的时光。','雨再大也扰不了一颗专注的心，反而让人更加沉静。','雨天是最好的借口，不出门不社交，只用来提升自己。','窗外的雨和你桌上的灯，就是今天最好的学习搭档。']
  };

  aboutToAppear(): void { this.updateDate(); this.loadW(); this.checkOnline(); this.loadUserInfo(); this.timer = setInterval(() => this.checkOnline(), 3000); }
  aboutToDisappear(): void { if (this.timer !== -1) clearInterval(this.timer); }

  async loadUserInfo(): Promise<void> {
    const state = await getLoginState();
    if (state) {
      this.phoneNumber = state.phone;
      this.nickname = `用户${state.phone.slice(-4)}`;
      // 根据手机号生成固定颜色
      const hash = state.phone.split('').reduce((s, c) => s + c.charCodeAt(0), 0);
      this.avatarColor = this.avatarColors[hash % this.avatarColors.length];
      // 加载已保存头像索引
      const saved = await getAvatar();
      const idx = parseInt(saved || '0');
      if (!isNaN(idx) && idx >= 0 && idx < this.customAvatars.length) {
        this.avatarIdx = idx;
      }
    }
  }

  async selectAvatar(idx: number): Promise<void> {
    this.avatarIdx = idx;
    await saveAvatar(String(idx));
  }

  async doLogout(): Promise<void> {
    await clearLoginState();
    router.replaceUrl({ url: 'pages/Login' });
  }

  updateDate(): void { const n = new Date(); const w = ['日','一','二','三','四','五','六']; this.dateFull = `${n.getFullYear()}年${(n.getMonth()+1).toString().padStart(2,'0')}月${n.getDate().toString().padStart(2,'0')}日 星期${w[n.getDay()]}`; }

  pickTip(): void { const t = this.weather.text; let c = 'sunny'; if (t.includes('雨')) c = 'rain'; else if (t.includes('雪')) c = 'rain'; else if (t.includes('霾')) c = 'rain'; else if (t.includes('雾')) c = 'rain'; else if (t.includes('阴')) c = 'overcast'; else if (t.includes('多云')) c = 'cloudy'; else if (t.includes('晴')) c = 'sunny'; const l = this.tips[c] || this.tips['sunny']; this.tip = l[Math.floor(Math.random() * l.length)]; }

  async loadW(): Promise<void> { try { this.weather = await fetchWeather(); this.pickTip(); } catch (e) {} }
  async checkOnline(): Promise<void> { try { this.online = await queryDeviceOnline(); } catch (e) { this.online = false; } }

  build() {
    Column() {
      Row() { Text('星之空间').fontSize(20).fontWeight(FontWeight.Bold).fontColor('#FFFFFF') }
      .width('100%').padding({ left: 18, right: 18, top: 14, bottom: 14 }).backgroundColor(Blue)

      Tabs({ index: $$this.tab }) {
        TabContent() { this.DeviceTab() }.tabBar(this.TabLabel(0, '设备'))
        TabContent() { this.DiscoverTab() }.tabBar(this.TabLabel(1, '发现'))
        TabContent() { this.MineTab() }.tabBar(this.TabLabel(2, '我的'))
      }
      .layoutWeight(1).barPosition(BarPosition.End).scrollable(false)
    }.width('100%').height('100%')
  }

  @Builder DeviceTab() {
    Stack() {
      Image($r('app.media.device_bg')).width('100%').height('100%').objectFit(ImageFit.Cover)
      Column() {
        Column() {
          Row() { Text(this.dateFull).fontSize(17).fontWeight(FontWeight.Bold).fontColor('#FFFFFF'); Blank(); Row({ space: 4 }) { Text(this.weather.icon).fontSize(20); Text(`${this.weather.temp}°  ${this.weather.text}`).fontSize(15).fontWeight(FontWeight.Medium).fontColor('#FFFFFF') } }.width('100%')
          Text(this.tip).fontSize(12).fontColor('#FFECB3').maxLines(2).width('100%').margin({ top: 4 })
        }.width('100%').padding(14).borderRadius(12).margin({ left: 16, right: 16, top: 18, bottom: 14 }).backgroundColor('#4D000000')
        Scroll() {
          Column({ space: 12 }) {
            Row({ space: 12 }) {
              Column() { Text('🪑').fontSize(28) }.width(56).height(56).backgroundColor('#F5F0E8').borderRadius(14).justifyContent(FlexAlign.Center)
              Column({ space: 4 }) { Text('星砚一号桌').fontSize(16).fontWeight(FontWeight.Medium).fontColor('#3D3226'); Row({ space: 5 }) { Circle({ width: 6, height: 6 }).fill(this.online ? '#6BCB77' : '#FF3B30'); Text(this.online ? '在线' : '离线').fontSize(12).fontColor(this.online ? '#6BCB77' : '#FF3B30') } }.alignItems(HorizontalAlign.Start).layoutWeight(1)
              Text('›').fontSize(24).fontColor('#8B7D6B')
            }.width('100%').padding(16).backgroundColor('#FFFFFF').borderRadius(16).onClick(() => router.pushUrl({ url: 'pages/ControlPage' }))
            Button('＋ 添加设备').fontSize(13).height(44).width('100%').borderRadius(14).backgroundColor('#FFFFFF').fontColor('#8B7D6B')
          }.width('100%').padding({ left: 20, right: 20 })
        }.layoutWeight(1).scrollBar(BarState.Off)
      }.width('100%').height('100%')
    }.width('100%').height('100%')
  }

  private bannerData: BannerItem[] = [
    { title: '专注每一刻', subtitle: '智能书桌伴你高效学习', emoji: '', bg: ['#5B9BD5', '#8EC5FC'], image: $r('app.media.banner1') },
    { title: '守护好坐姿', subtitle: '实时监测，及时提醒', emoji: '', bg: ['#6BCB77', '#A8E6CF'], image: $r('app.media.banner2') },
    { title: '成长看得见', subtitle: '每周报告记录你的进步', emoji: '', bg: ['#FF8C42', '#FFD3B6'], image: $r('app.media.banner3') }
  ];

  @Builder DiscoverTab() {
    Column({ space: 0 }) {
      // 轮播区
      Swiper() {
        ForEach(this.bannerData, (item: BannerItem) => {
          Stack() {
            if (item.image) {
              Image(item.image).width('100%').height('100%').objectFit(ImageFit.Cover).borderRadius(14)
            } else {
              Column().width('100%').height('100%').linearGradient({ direction: GradientDirection.Right, colors: [[item.bg[0], 0.0], [item.bg[1], 1.0]] })
            }
            Row() {
              Blank().width(24)
              Column({ space: 6 }) {
                Text(item.title).fontSize(20).fontWeight(FontWeight.Bold).fontColor('#FFFFFF')
                Text(item.subtitle).fontSize(13).fontColor('#FFFFFF').opacity(0.85)
              }.alignItems(HorizontalAlign.Start).layoutWeight(1)
            }.width('100%').height('100%').padding({ right: 20, top: 20, bottom: 20 }).alignItems(VerticalAlign.Center)
          }.width('100%').height('100%').borderRadius(14)
        })
      }
      .width('100%').height(210)
      .autoPlay(true)
      .interval(4000)
      .indicator(Indicator.dot().bottom(10).color('#FFFFFF').selectedColor('#333333'))
      .borderRadius(14)
      .padding({ left: 16, right: 16, top: 16 })

      // 功能列表
      Scroll() {
        Column({ space: 12 }) {
          Text('AI 学习分析').fontSize(13).fontColor('#8B7D6B').width('100%').padding({ bottom: 2 })
          Row({ space: 12 }) {
            Column() { Text('📊').fontSize(36) }.width(52).height(52).backgroundColor('#EDF3FA').borderRadius(14).justifyContent(FlexAlign.Center)
            Column({ space: 3 }) { Text('每周学习报告').fontSize(15).fontWeight(FontWeight.Medium).fontColor('#3D3226'); Text('时长统计 · 作息分析 · 坐姿建议').fontSize(11).fontColor('#8B7D6B') }.alignItems(HorizontalAlign.Start).layoutWeight(1)
            Text('›').fontSize(20).fontColor('#B0A89C')
          }.width('100%').padding(14).backgroundColor('#FFFFFF').borderRadius(16).onClick(() => router.pushUrl({ url: 'pages/ReportPage' }))
          Row({ space: 12 }) {
            Column() { Image($r('app.media.findimage')).width(52).height(52).borderRadius(14).objectFit(ImageFit.Cover) }.width(52).height(52).borderRadius(14).justifyContent(FlexAlign.Center)
            Column({ space: 3 }) { Text('远程监督').fontSize(15).fontWeight(FontWeight.Medium).fontColor('#3D3226'); Text('实时状态 · 专注监测 · 一键提醒').fontSize(11).fontColor('#8B7D6B') }.alignItems(HorizontalAlign.Start).layoutWeight(1)
            Text('›').fontSize(20).fontColor('#B0A89C')
          }.width('100%').padding(14).backgroundColor('#FFFFFF').borderRadius(16).onClick(() => router.pushUrl({ url: 'pages/WatchModePage' }))
          Row({ space: 12 }) {
            Column() { Text('🍅').fontSize(36) }.width(52).height(52).backgroundColor('#FFF0E6').borderRadius(14).justifyContent(FlexAlign.Center)
            Column({ space: 3 }) { Text('学习番茄钟').fontSize(15).fontWeight(FontWeight.Medium).fontColor('#3D3226'); Text('25分钟专注 · 5分钟休息 · 提升效率').fontSize(11).fontColor('#8B7D6B') }.alignItems(HorizontalAlign.Start).layoutWeight(1)
            Text('›').fontSize(20).fontColor('#B0A89C')
          }.width('100%').padding(14).backgroundColor('#FFFFFF').borderRadius(16).onClick(() => router.pushUrl({ url: 'pages/PomodoroPage' }))
          Text('基于设备采集的久坐时长、坐姿、专注度等数据，AI 自动生成分析报告').fontSize(11).fontColor('#A09888').padding({ left: 4, right: 4, top: 6 }).width('100%')
        }.width('100%').padding({ left: 20, right: 20 })
      }.layoutWeight(1).scrollBar(BarState.Off).translate({ y: -20 })
    }.width('100%').height('100%').linearGradient({ direction: GradientDirection.Bottom, colors: Warm })
  }

  @Builder MineTab() {
    Stack() {
      Column().width('100%').height('100%').linearGradient({ direction: GradientDirection.Bottom, colors: Warm })
      Column() {
        Scroll() {
          Column({ space: 0 }) {
            // 头像区
            Column({ space: 10 }) {
              this.AvatarContent()
              Text('点击更换头像').fontSize(10).fontColor('#B0A89C')
              Text(this.nickname || '智能书桌用户').fontSize(18).fontWeight(FontWeight.Medium).fontColor('#3D3226')
              Text(this.phoneNumber ? this.phoneNumber.replace(/(\d{3})\d{4}(\d{4})/, '$1****$2') : '').fontSize(13).fontColor('#8B7D6B')
            }.width('100%').padding({ top: 28, bottom: 20 }).alignItems(HorizontalAlign.Center)

            // 菜单
            Column() {
              this.MenuRow('☎', '账号信息'); Divider().color('#F0EBE3')
              this.MenuRow('◎', '设备管理'); Divider().color('#F0EBE3')
              this.MenuRow('⚙', '软件设置', () => router.pushUrl({ url: 'pages/SettingsPage' })); Divider().color('#F0EBE3')
              this.MenuRow('ⓘ', '关于本应用')
            }.width('100%').backgroundColor('#FFFFFF').borderRadius(16).padding({ left: 16, right: 16 }).margin({ left: 20, right: 20 })

            // 退出登录
            Button('退出登录').fontSize(14).height(44).width('100%').borderRadius(12)
              .backgroundColor('#FFFFFF').fontColor('#FF3B30')
              .margin({ left: 20, right: 20, top: 24 })
              .onClick(() => { this.doLogout(); })

            Text('v1.0.0').fontSize(12).fontColor('#A09888').margin({ top: 16 })
          }.width('100%')
        }.layoutWeight(1).scrollBar(BarState.Off)
      }.width('100%').height('100%')

      // 头像选择面板
      if (this.showPicker) {
        Column() {
          Column() {
            Text('选择头像').fontSize(16).fontWeight(FontWeight.Medium).fontColor('#333').width('100%').margin({ bottom: 14 })

            Flex({ wrap: FlexWrap.Wrap }) {
              ForEach(this.customAvatars, (img: Resource, i: number) => {
                Image(img).width(52).height(52).borderRadius(26).objectFit(ImageFit.Cover)
                  .border({ width: this.avatarIdx === i ? 2.5 : 0, color: '#5B9BD5' })
                  .margin({ right: 10, bottom: 10 })
                  .onClick(() => { this.selectAvatar(i); this.showPicker = false; })
              })
            }.width('100%')

            Button('关闭').fontSize(13).height(36).width('100%').borderRadius(10).backgroundColor('#F5F5F5').fontColor('#666').margin({ top: 16 }).onClick(() => { this.showPicker = false; })
          }.width('100%').padding(20).backgroundColor('#FFFFFF').borderRadius(16)
        }.width('100%').height('100%').padding(20).justifyContent(FlexAlign.Center).backgroundColor('#80000000')
        .position({ x: 0, y: 0 })
      }
    }.width('100%').height('100%')
  }

  @Builder MenuRow(i: string, t: string, cb?: () => void) {
    Row() { Text(`${i}  ${t}`).fontSize(15).fontColor('#3D3226').layoutWeight(1); Text('›').fontSize(18).fontColor('#B0A89C') }
    .width('100%').height(48).alignItems(VerticalAlign.Center).onClick(() => { if (cb) cb(); })
  }

  @Builder AvatarContent() {
    Stack() {
      Circle({ width: 68, height: 68 }).fill(this.avatarColor)
      Image(this.customAvatars[this.avatarIdx]).width(68).height(68).borderRadius(34).objectFit(ImageFit.Cover)
    }.onClick(() => { this.showPicker = true; })
  }

  @Builder TabLabel(idx: number, label: string) {
    Column({ space: 0 }) {
      if (this.tab === idx) { Circle({ width: 4, height: 4 }).fill(Blue).margin({ bottom: 3 }) }
      else { Circle({ width: 4, height: 4 }).fill(Color.Transparent).margin({ bottom: 3 }) }
      Text(label).fontSize(14).fontWeight(this.tab === idx ? FontWeight.Medium : FontWeight.Normal).fontColor(this.tab === idx ? Blue : '#B0A89C')
    }.width('100%').padding({ top: 10, bottom: 10 }).alignItems(HorizontalAlign.Center)
  }
}
