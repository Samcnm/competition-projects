import { queryDeviceShadow, sendCommandEx, SensorData, CmdParams } from './IotdaService';
import { DeviceData } from '../models/DeviceData';

export { queryDeviceShadow, sendCommandEx, SensorData, CmdParams };

export async function queryDeviceData(): Promise<DeviceData> {
  const s = await queryDeviceShadow();
  const d = new DeviceData();
  // 环境
  d.illumination = s.illumination;
  d.temperature = s.temperature;
  d.humidity = s.humidity;
  d.smokePPM = s.smokePPM;
  // 设备状态
  d.lightStatus = s.lightStatus;
  d.liftStatus = s.liftStatus;
  d.fanState = s.fanState;
  d.fanMode = s.fanMode;
  d.autoStatus = s.autoStatus;
  // 健康/姿态
  d.deskHeight = s.deskHeight;
  d.seatState = s.seatState;
  d.sittingMinutes = s.sittingMinutes;
  d.postureState = s.postureState;
  d.headPitch = s.headPitch;
  // 学习
  d.focusScore = s.focusScore;
  return d;
}
