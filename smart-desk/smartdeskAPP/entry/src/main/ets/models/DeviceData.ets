/**
 * 设备数据模型 — 智能书桌 15 个字段
 */

export class DeviceData {
  // ===== 环境 =====
  illumination: string = '--';
  temperature: string = '--';
  humidity: string = '--';
  smokePPM: string = '--';

  // ===== 设备状态 =====
  lightStatus: string = 'OFF';
  liftStatus: string = 'STOP';
  fanState: string = 'OFF';
  fanMode: string = 'AUTO';
  autoStatus: string = 'OFF';

  // ===== 健康/姿态 =====
  deskHeight: string = '--';
  seatState: string = '0';
  sittingMinutes: string = '0';
  postureState: string = 'Normal';
  headPitch: string = '0';

  // ===== 学习 =====
  focusScore: string = '0';

  // ---- 从设备影子 JSON 解析 ----

  static fromShadow(body: ShadowBody): DeviceData {
    const d = new DeviceData();
    try {
      const list = body.shadow;
      if (list && list.length > 0) {
        const props = list[0].reported?.properties;
        if (props) {
          if (props.illumination !== undefined) d.illumination = props.illumination.trim();
          if (props.temperature !== undefined) d.temperature = props.temperature.trim();
          if (props.humidity !== undefined) d.humidity = props.humidity.trim();
          if (props.smokePPM !== undefined) d.smokePPM = props.smokePPM.trim();
          if (props.lightStatus !== undefined) d.lightStatus = props.lightStatus.trim();
          if (props.liftStatus !== undefined) d.liftStatus = props.liftStatus.trim();
          if (props.fanState !== undefined) d.fanState = props.fanState.trim();
          if (props.fanMode !== undefined) d.fanMode = props.fanMode.trim();
          if (props.autoStatus !== undefined) d.autoStatus = props.autoStatus.trim();
          if (props.deskHeight !== undefined) d.deskHeight = props.deskHeight.trim();
          if (props.seatState !== undefined) d.seatState = props.seatState.trim();
          if (props.sittingMinutes !== undefined) d.sittingMinutes = props.sittingMinutes.trim();
          if (props.postureState !== undefined) d.postureState = props.postureState.trim();
          if (props.headPitch !== undefined) d.headPitch = props.headPitch.trim();
          if (props.focusScore !== undefined) d.focusScore = props.focusScore.trim();
        }
      }
    } catch (e) {
      console.error('DeviceData parse error');
    }
    return d;
  }
}

// ---- 设备影子 JSON 结构 ----

export interface ShadowProps {
  illumination?: string;
  temperature?: string;
  humidity?: string;
  smokePPM?: string;
  lightStatus?: string;
  liftStatus?: string;
  fanState?: string;
  fanMode?: string;
  autoStatus?: string;
  deskHeight?: string;
  seatState?: string;
  sittingMinutes?: string;
  postureState?: string;
  headPitch?: string;
  focusScore?: string;
}

export interface ShadowReported {
  properties?: ShadowProps;
}

export interface ShadowItem {
  service_id: string;
  reported: ShadowReported;
}

export interface ShadowBody {
  device_id?: string;
  shadow?: ShadowItem[];
}
