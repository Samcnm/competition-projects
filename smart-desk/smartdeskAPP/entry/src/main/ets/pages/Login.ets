import { router } from '@kit.ArkUI';
import { sendVerificationCode, login, LoginResult } from '../service/AuthService';
import { saveLoginState } from '../utils/StorageHelper';
import { hilog } from '@kit.PerformanceAnalysisKit';

const DOMAIN = 0x0002;
const TAG = 'Login';
const COUNTDOWN_SECONDS = 60;

@Entry
@Component
struct Login {
  @State phone: string = '';
  @State code: string = '';
  @State isSending: boolean = false;
  @State countdown: number = 0;
  @State isLoggingIn: boolean = false;
  @State toastMsg: string = '';
  @State showToast: boolean = false;

  private countdownTimer: number = -1;

  aboutToDisappear(): void {
    this.stopCountdown();
  }

  // ---- Toast ----

  private showMessage(msg: string): void {
    this.toastMsg = msg;
    this.showToast = true;
    setTimeout(() => {
      this.showToast = false;
      this.toastMsg = '';
    }, 2000);
  }

  // ---- 倒计时 ----

  private startCountdown(): void {
    this.countdown = COUNTDOWN_SECONDS;
    this.countdownTimer = setInterval(() => {
      this.countdown--;
      if (this.countdown <= 0) {
        this.stopCountdown();
      }
    }, 1000);
  }

  private stopCountdown(): void {
    if (this.countdownTimer !== -1) {
      clearInterval(this.countdownTimer);
      this.countdownTimer = -1;
    }
    this.countdown = 0;
    this.isSending = false;
  }

  // ---- 校验 ----

  private isValidPhone(phone: string): boolean {
    return /^1[3-9]\d{9}$/.test(phone);
  }

  // ---- 业务 ----

  async onSendCode(): Promise<void> {
    const p = this.phone.trim();
    if (p === '') {
      this.showMessage('请输入手机号');
      return;
    }
    if (!this.isValidPhone(p)) {
      this.showMessage('请输入正确的手机号');
      return;
    }

    this.isSending = true;
    try {
      await sendVerificationCode(p);
      this.showMessage('验证码已发送');
      this.startCountdown();
    } catch (e) {
      this.isSending = false;
      this.showMessage(e instanceof Error ? e.message : '发送失败，请重试');
    }
  }

  async onLogin(): Promise<void> {
    const p = this.phone.trim();
    const c = this.code.trim();

    if (p === '') {
      this.showMessage('请输入手机号');
      return;
    }

    // ===== 测试账号通道 =====
    if (p === '00000000000') {
      this.isLoggingIn = true;
      await saveLoginState('test_token', p, Date.now() + 365 * 24 * 3600 * 1000);
      this.showMessage('测试账号登录成功');
      setTimeout(() => { router.replaceUrl({ url: 'pages/MainPage' }); }, 400);
      this.isLoggingIn = false;
      return;
    }

    if (!this.isValidPhone(p)) {
      this.showMessage('请输入正确的手机号');
      return;
    }
    if (c === '') {
      this.showMessage('请输入验证码');
      return;
    }

    this.isLoggingIn = true;
    try {
      const result: LoginResult = await login(p, c);
      if (result.success) {
        await saveLoginState(result.token, p, result.expireAt);
        this.showMessage('登录成功');
        setTimeout(() => {
          router.replaceUrl({ url: 'pages/MainPage' });
        }, 400);
      }
    } catch (e) {
      this.showMessage(e instanceof Error ? e.message : '登录失败，请重试');
    } finally {
      this.isLoggingIn = false;
    }
  }

  // ---- UI ----

  build() {
    Stack() {
      Column() {
        // ======= 顶部品牌区 =======
        Stack() {
          Image($r('app.media.Login_background'))
            .width('100%')
            .height('100%')
            .objectFit(ImageFit.Cover)

          Column({ space: 6 }) {
            Text('星砚书桌')
              .fontSize(32)
              .fontWeight(FontWeight.Bold)
              .fontColor('#fa000000')
            Text('智能生活，触手可及')
              .fontSize(14)
              .fontColor('#ff060505')
              .opacity(0.8)
          }
          .alignItems(HorizontalAlign.Start)
          .width('100%')
          .padding({ left: 32, top: 48 })
        }
        .width('100%')
        .height(250)
        .clip(true)

        // ======= 登录卡片 =======
        Column({ space: 0 }) {
          // 手机号
          Column({ space: 6 }) {
            Text('手机号')
              .fontSize(13)
              .fontColor('#8E8E93')
              .fontWeight(FontWeight.Medium)
              .padding({ left: 4 })

            Row() {
              Text('+86')
                .fontSize(16)
                .fontColor('#333333')
                .fontWeight(FontWeight.Medium)
                .margin({ right: 12 })

              Divider()
                .vertical(true)
                .height(20)
                .color('#E5E5EA')
                .margin({ right: 12 })

              TextInput({ placeholder: '请输入手机号', text: this.phone })
                .type(InputType.PhoneNumber)
                .maxLength(11)
                .fontSize(16)
                .layoutWeight(1)
                .height(44)
                .backgroundColor(Color.Transparent)
                .border({ width: 0 })
                .padding(0)
                .onChange((value: string) => {
                  this.phone = value;
                })
            }
            .width('100%')
            .height(44)
          }
          .width('100%')
          .padding({ left: 4, right: 4, top: 4, bottom: 1 })

          Divider().width('100%').height(0.5).color('#E5E5EA')

          // 验证码
          Column({ space: 6 }) {
            Text('验证码')
              .fontSize(13)
              .fontColor('#8E8E93')
              .fontWeight(FontWeight.Medium)
              .padding({ left: 4 })

            Row() {
              TextInput({ placeholder: '请输入6位验证码', text: this.code })
                .type(InputType.Number)
                .maxLength(6)
                .fontSize(16)
                .layoutWeight(1)
                .height(44)
                .backgroundColor(Color.Transparent)
                .border({ width: 0 })
                .padding(0)
                .onChange((value: string) => {
                  this.code = value;
                })

              Button(this.getCodeBtnText())
                .fontSize(13)
                .fontWeight(FontWeight.Medium)
                .height(34)
                .borderRadius(17)
                .backgroundColor(Color.Transparent)
                .fontColor(this.getCodeBtnColor())
                .enabled(this.getCodeBtnEnabled())
                .padding({ left: 14, right: 14 })
                .border({ width: 1, color: this.getCodeBtnColor(), style: BorderStyle.Solid })
                .onClick(() => {
                  this.onSendCode();
                })
            }
            .width('100%')
            .height(44)
          }
          .width('100%')
          .padding({ left: 4, right: 4, top: 16, bottom: 4 })
        }
        .width('100%')
        .backgroundColor('#FFFFFF')
        .borderRadius({ bottomLeft: 16, bottomRight: 16 })
        .padding({ left: 24, right: 24, top: 24, bottom: 24 })
        .shadow({ radius: 12, color: '#18000000', offsetX: 0, offsetY: 4 })
        .margin({ left: 12, right: 12, top: 0 })

        // ======= 登录按钮 =======
        Row() {
          Button(this.isLoggingIn ? '登录中...' : '登 录')
            .fontSize(17)
            .fontWeight(FontWeight.Bold)            .fontSize(12)
            .backgroundColor('#007AFF')
            .fontColor('#FFFFFF')
            .height(50)
            .layoutWeight(1)
            .borderRadius(25)
            .enabled(!this.isLoggingIn)
            .shadow({ radius: 8, color: '#40007AFF', offsetX: 0, offsetY: 4 })
            .onClick(() => {
              this.onLogin();
            })
        }
        .width('100%')
        .padding({ left: 24, right: 24 })
        .margin({ top: 32 })

        // ======= 底部协议提示 =======
        Row() {
          Text('登录即表示同意')

            .fontColor('#8E8E93')
          Text('《用户协议》')
            .fontSize(12)
            .fontColor('#007AFF')
          Text('和')
            .fontSize(12)
            .fontColor('#8E8E93')
          Text('《隐私政策》')
            .fontSize(12)
            .fontColor('#007AFF')
        }
        .margin({ top: 20 })

        Blank()
      }
      .width('100%')
      .height('100%')
      .backgroundColor('#F2F2F7')

      // Toast 浮层
      if (this.showToast) {
        Column() {
          Text(this.toastMsg)
            .fontSize(14)
            .fontColor('#FFFFFF')
            .padding({ left: 24, right: 24, top: 12, bottom: 12 })
            .backgroundColor('#CC000000')
            .borderRadius(22)
        }
        .width('100%')
        .position({ bottom: 120 })
        .alignItems(HorizontalAlign.Center)
        .transition(TransitionEffect.OPACITY.animation({ duration: 300 }))
      }
    }
    .width('100%')
    .height('100%')
  }

  // ---- 验证码按钮动态样式 ----

  private getCodeBtnText(): string {
    if (this.isSending && this.countdown === 0) {
      return '发送中';
    }
    if (this.countdown > 0) {
      return `${this.countdown}s`;
    }
    return '获取验证码';
  }

  private getCodeBtnColor(): string {
    if (this.isSending || this.countdown > 0) {
      return '#C7C7CC';
    }
    if (this.phone.trim().length >= 11) {
      return '#007AFF';
    }
    return '#C7C7CC';
  }

  private getCodeBtnEnabled(): boolean {
    if (this.isSending || this.countdown > 0) {
      return false;
    }
    return this.phone.trim().length >= 11;
  }
}
