import { http } from '@kit.NetworkKit';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { IOTDA_CONFIG } from './IotdaConfig';

const DOMAIN = 0x0001;
const TAG = 'IotdaService';

const IAM_AUTH_URL = 'https://iam.myhuaweicloud.com/v3/auth/tokens';
const { IOTDA_HOST, PROJECT_ID, DEVICE_ID, IAM_ACCOUNT, IAM_PASSWORD, IAM_DOMAIN_NAME } = IOTDA_CONFIG;
const SERVICE_ID = 'smartDesk';

let authToken: string = '';
let tokenExpireTime: number = 0;

// ---- 复用 HTTP 客户端 ----
const httpClient: http.HttpRequest = http.createHttp();

// ---- Interface definitions ----

interface UserDomain { name: string; }
interface IamUser { name: string; password: string; domain: UserDomain; }
interface IamPwd { user: IamUser; }
interface IamId { methods: string[]; password: IamPwd; }
interface ScopeProject { id: string; name: string; }
interface ScopeDomain { name: string; }
interface IamScopeObj { project: ScopeProject; domain: ScopeDomain; }
interface IamAuthObj { identity: IamId; scope: IamScopeObj; }
interface IamReqBody { auth: IamAuthObj; }

interface ShadowProps {
  illumination?: string | number; temperature?: string | number;
  humidity?: string | number; smokePPM?: string | number;
  lightStatus?: string | number; liftStatus?: string | number;
  fanState?: string | number; fanMode?: string | number;
  autoStatus?: string | number; deskHeight?: string | number;
  seatState?: string | number; sittingMinutes?: string | number;
  postureState?: string | number; headPitch?: string | number;
  focusScore?: string | number;
}
interface ShadowItem { service_id: string; reported: ShadowReported; }
interface ShadowReported { properties?: ShadowProps; event_time?: string; }
interface ShadowBody { device_id?: string; shadow?: ShadowItem[]; }

// ---- SensorData ----

export class SensorData {
  illumination: string = '--'; temperature: string = '--';
  humidity: string = '--'; smokePPM: string = '--';
  lightStatus: string = '--'; liftStatus: string = '--';
  fanState: string = '--'; fanMode: string = '--';
  autoStatus: string = '--'; deskHeight: string = '--';
  seatState: string = '--'; sittingMinutes: string = '--';
  postureState: string = '--'; headPitch: string = '--';
  focusScore: string = '--';

  private static asStr(v: Object): string {
    if (typeof v === 'string') return v.trim();
    if (typeof v === 'number') return String(v);
    return String(v);
  }

  static fromShadow(body: ShadowBody): SensorData {
    const data = new SensorData();
    try {
      const list = body.shadow;
      if (list && list.length > 0) {
        let props: ShadowProps | undefined = undefined;
        for (let i = 0; i < list.length; i++) {
          const item = list[i];
          if (item.service_id === SERVICE_ID || item.service_id === 'smartDesk' || !item.service_id) {
            props = item.reported?.properties;
            if (props) break;
          }
        }
        if (!props) {
          for (let i = 0; i < list.length; i++) {
            props = list[i].reported?.properties;
            if (props) break;
          }
        }
        if (props) {
          if (props.illumination !== undefined && props.illumination !== null) data.illumination = SensorData.asStr(props.illumination);
          if (props.temperature !== undefined && props.temperature !== null) data.temperature = SensorData.asStr(props.temperature);
          if (props.humidity !== undefined && props.humidity !== null) data.humidity = SensorData.asStr(props.humidity);
          if (props.smokePPM !== undefined && props.smokePPM !== null) data.smokePPM = SensorData.asStr(props.smokePPM);
          if (props.lightStatus !== undefined && props.lightStatus !== null) data.lightStatus = SensorData.asStr(props.lightStatus);
          if (props.liftStatus !== undefined && props.liftStatus !== null) data.liftStatus = SensorData.asStr(props.liftStatus);
          if (props.fanState !== undefined && props.fanState !== null) data.fanState = SensorData.asStr(props.fanState);
          if (props.fanMode !== undefined && props.fanMode !== null) data.fanMode = SensorData.asStr(props.fanMode);
          if (props.autoStatus !== undefined && props.autoStatus !== null) data.autoStatus = SensorData.asStr(props.autoStatus);
          if (props.deskHeight !== undefined && props.deskHeight !== null) data.deskHeight = SensorData.asStr(props.deskHeight);
          if (props.seatState !== undefined && props.seatState !== null) data.seatState = SensorData.asStr(props.seatState);
          if (props.sittingMinutes !== undefined && props.sittingMinutes !== null) data.sittingMinutes = SensorData.asStr(props.sittingMinutes);
          if (props.postureState !== undefined && props.postureState !== null) data.postureState = SensorData.asStr(props.postureState);
          if (props.headPitch !== undefined && props.headPitch !== null) data.headPitch = SensorData.asStr(props.headPitch);
          if (props.focusScore !== undefined && props.focusScore !== null) data.focusScore = SensorData.asStr(props.focusScore);
        }
      }
    } catch (e) {
      hilog.error(DOMAIN, TAG, `Parse error: ${e}`);
    }
    return data;
  }
}

// ---- Auth ----

function buildIamBody(): IamReqBody {
  const ud: UserDomain = { name: IAM_DOMAIN_NAME };
  const usr: IamUser = { name: IAM_ACCOUNT, password: IAM_PASSWORD, domain: ud };
  const pwd: IamPwd = { user: usr };
  const id: IamId = { methods: ['password'], password: pwd };
  const proj: ScopeProject = { id: PROJECT_ID, name: 'cn-north-4' };
  const dom: ScopeDomain = { name: IAM_DOMAIN_NAME };
  const scope: IamScopeObj = { project: proj, domain: dom };
  const auth: IamAuthObj = { identity: id, scope: scope };
  return { auth: auth };
}

async function getAuthToken(force: boolean = false): Promise<string> {
  if (!force && authToken !== '' && Date.now() < tokenExpireTime - 300000) {
    return authToken;
  }
  const bodyStr = JSON.stringify(buildIamBody());
  const resp = await httpClient.request(IAM_AUTH_URL, {
    method: http.RequestMethod.POST,
    header: { 'Content-Type': 'application/json;charset=utf-8' },
    extraData: bodyStr,
    expectDataType: http.HttpDataType.STRING,
    connectTimeout: 10000,
    readTimeout: 10000
  });
  const hdrs = resp.header as Record<string, string>;
  const tok = hdrs['X-Subject-Token'] || hdrs['x-subject-token'];
  if (tok !== undefined && tok !== '') {
    authToken = tok;
    tokenExpireTime = Date.now() + 24 * 60 * 60 * 1000;
    return authToken;
  }
  throw new Error('Auth failed');
}

// ---- Internal retry helper ----

type HttpRequestFn = (token: string) => Promise<http.HttpResponse>;

async function requestWithRetry(fn: HttpRequestFn): Promise<http.HttpResponse> {
  let token = await getAuthToken();
  let resp = await fn(token);
  if (resp.responseCode === 401 || resp.responseCode === 403) {
    authToken = '';
    token = await getAuthToken(true);
    resp = await fn(token);
  }
  return resp;
}

// ---- API calls ----

export async function queryDeviceShadow(): Promise<SensorData> {
  const url = `${IOTDA_HOST}/v5/iot/${PROJECT_ID}/devices/${DEVICE_ID}/shadow`;
  const resp = await requestWithRetry(async (token: string): Promise<http.HttpResponse> => {
    return await httpClient.request(url, {
      method: http.RequestMethod.GET,
      header: { 'Content-Type': 'application/json;charset=utf-8', 'X-Auth-Token': token },
      expectDataType: http.HttpDataType.STRING,
      connectTimeout: 8000,
      readTimeout: 8000
    });
  });
  if (resp.responseCode === 200) {
    const parsed: ShadowBody = JSON.parse(resp.result as string) as ShadowBody;
    return SensorData.fromShadow(parsed);
  }
  throw new Error('Shadow failed');
}

// 解析华为云 event_time: 20260708T093138Z → Unix ms
function parseEventTime(et: string): number {
  // 格式: YYYYMMDDTHHMMSSZ
  const m = et.match(/^(\d{4})(\d{2})(\d{2})T(\d{2})(\d{2})(\d{2})Z$/);
  if (m) {
    return Date.UTC(parseInt(m[1]), parseInt(m[2]) - 1, parseInt(m[3]),
      parseInt(m[4]), parseInt(m[5]), parseInt(m[6]));
  }
  return Date.parse(et); // fallback
}

// ---- 设备在线（通过影子 event_time 判断） ----

export async function queryDeviceOnline(): Promise<boolean> {
  try {
    const url = `${IOTDA_HOST}/v5/iot/${PROJECT_ID}/devices/${DEVICE_ID}/shadow`;
    const resp = await requestWithRetry(async (token: string): Promise<http.HttpResponse> => {
      return await httpClient.request(url, {
        method: http.RequestMethod.GET,
        header: { 'Content-Type': 'application/json;charset=utf-8', 'X-Auth-Token': token },
        expectDataType: http.HttpDataType.STRING,
        connectTimeout: 5000,
        readTimeout: 5000
      });
    });
    if (resp.responseCode === 200) {
      const parsed: ShadowBody = JSON.parse(resp.result as string) as ShadowBody;
      const list = parsed.shadow;
      if (list && list.length > 0) {
        for (let i = 0; i < list.length; i++) {
          const et = list[i].reported?.event_time;
          if (et) {
            const t = parseEventTime(et);
            if (!isNaN(t) && Date.now() - t < 60000) return true;
          }
        }
      }
    }
  } catch (e) {
    // ignore
  }
  return false;
}

interface CmdParas { onoff: string; }
interface CmdBody { service_id: string; command_name: string; paras: CmdParas; }

export async function sendCommand(commandName: string, onoff: string): Promise<boolean> {
  const url = `${IOTDA_HOST}/v5/iot/${PROJECT_ID}/devices/${DEVICE_ID}/commands`;
  const cmd: CmdBody = { service_id: SERVICE_ID, command_name: commandName, paras: { onoff: onoff } };
  const bodyStr = JSON.stringify(cmd);
  const resp = await requestWithRetry(async (token: string): Promise<http.HttpResponse> => {
    return await httpClient.request(url, {
      method: http.RequestMethod.POST,
      header: { 'Content-Type': 'application/json;charset=utf-8', 'X-Auth-Token': token },
      extraData: bodyStr,
      expectDataType: http.HttpDataType.STRING,
      connectTimeout: 10000,
      readTimeout: 10000
    });
  });
  if (resp.responseCode === 401 || resp.responseCode === 403) throw new Error('Auth failed');
  return resp.responseCode === 200 || resp.responseCode === 201;
}

// ---- 灵活参数命令 ----

export interface CmdParams {
  onoff?: string; brightness?: number; temp?: number;
  lux?: number; ppm?: number; minutes?: number; mode?: string;
  scene?: string; value?: number;
}

interface CmdRequest { service_id: string; command_name: string; paras: CmdParams }

export async function sendCommandEx(name: string, params: CmdParams): Promise<boolean> {
  const url = `${IOTDA_HOST}/v5/iot/${PROJECT_ID}/devices/${DEVICE_ID}/commands`;
  const cmd: CmdRequest = { service_id: SERVICE_ID, command_name: name, paras: params };
  const bodyStr = JSON.stringify(cmd);
  hilog.info(DOMAIN, TAG, `CmdEx SEND: ${name} ${bodyStr.substring(0, 150)}`);
  const resp = await requestWithRetry(async (token: string): Promise<http.HttpResponse> => {
    return await httpClient.request(url, {
      method: http.RequestMethod.POST,
      header: { 'Content-Type': 'application/json;charset=utf-8', 'X-Auth-Token': token },
      extraData: bodyStr,
      expectDataType: http.HttpDataType.STRING,
      connectTimeout: 10000,
      readTimeout: 10000
    });
  });
  hilog.info(DOMAIN, TAG, `CmdEx DONE: code=${resp.responseCode} body=${(resp.result as string).substring(0, 100)}`);
  if (resp.responseCode === 401 || resp.responseCode === 403) throw new Error('Auth failed');
  return resp.responseCode === 200 || resp.responseCode === 201;
}
