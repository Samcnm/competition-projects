import { http } from '@kit.NetworkKit';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { API_BASE_URL } from '../utils/Config';

const DOMAIN = 0x0002;
const TAG = 'AuthService';

// ---- 类型定义 ----

export interface UserInfo {
  userId: string;
  phoneNumber: string;
  nickname: string;
  avatar: string;
}

export interface LoginResult {
  success: boolean;
  token: string;
  expireAt: number;  // Unix 毫秒时间戳
  user: UserInfo;
}

interface ApiResponse {
  code: number;
  message: string;
  data?: Record<string, Object>;
}

// ---- 内部工具 ----

function isHttpOk(code: number): boolean {
  return code === 200 || code === 201;
}

function parseError(body: string, httpCode: number): string {
  try {
    const parsed: ApiResponse = JSON.parse(body) as ApiResponse;
    return parsed.message || '请求失败';
  } catch (e) {
    return `HTTP ${httpCode}`;
  }
}

// ---- 公开 API ----

export async function sendVerificationCode(phone: string): Promise<boolean> {
  const url = `${API_BASE_URL}/api/send-sms`;
  const body = JSON.stringify({ phone_number: phone });
  hilog.info(DOMAIN, TAG, `sendCode: phone=${phone.substring(0, 3)}****`);

  const r = http.createHttp();
  try {
    const resp = await r.request(url, {
      method: http.RequestMethod.POST,
      header: { 'Content-Type': 'application/json;charset=utf-8' },
      extraData: body,
      expectDataType: http.HttpDataType.STRING,
      connectTimeout: 15000,
      readTimeout: 15000
    });

    const code = resp.responseCode;
    const result = resp.result as string;
    hilog.info(DOMAIN, TAG, `sendCode resp: ${code} ${result.substring(0, 200)}`);

    if (isHttpOk(code)) {
      return true;
    }
    throw new Error(parseError(result, code));
  } finally {
    r.destroy();
  }
}

export async function login(phone: string, code: string): Promise<LoginResult> {
  const url = `${API_BASE_URL}/api/login-by-sms`;
  const body = JSON.stringify({ phone_number: phone, code: code });
  hilog.info(DOMAIN, TAG, `login: phone=${phone.substring(0, 3)}****`);

  const r = http.createHttp();
  try {
    const resp = await r.request(url, {
      method: http.RequestMethod.POST,
      header: { 'Content-Type': 'application/json;charset=utf-8' },
      extraData: body,
      expectDataType: http.HttpDataType.STRING,
      connectTimeout: 15000,
      readTimeout: 15000
    });

    const code = resp.responseCode;
    const result = resp.result as string;
    hilog.info(DOMAIN, TAG, `login resp: ${code} ${result.substring(0, 200)}`);

    if (isHttpOk(code)) {
      const parsed: ApiResponse = JSON.parse(result) as ApiResponse;
      const data = parsed.data;
      if (data !== undefined && data !== null) {
        const token = (data['token'] as string) || '';
        const userData = data['user'] as Record<string, Object> | undefined;
        if (token !== '' && userData !== undefined) {
          const user: UserInfo = {
            userId: (userData['userId'] as string) || '',
            phoneNumber: (userData['phoneNumber'] as string) || phone,
            nickname: (userData['nickname'] as string) || '',
            avatar: (userData['avatar'] as string) || '',
          };
          // 后端 JWT 有效期 7 天
          const expireAt = Date.now() + 7 * 24 * 60 * 60 * 1000;
          return { success: true, token: token, expireAt: expireAt, user: user };
        }
      }
      hilog.error(DOMAIN, TAG, 'login resp missing token or user');
      throw new Error('登录响应异常');
    }

    throw new Error(parseError(result, code));
  } finally {
    r.destroy();
  }
}

// ---- Token 校验（可选，用于启动时检查登录态）----

export async function verifyToken(token: string): Promise<UserInfo | null> {
  const url = `${API_BASE_URL}/api/check-auth`;

  const r = http.createHttp();
  try {
    const resp = await r.request(url, {
      method: http.RequestMethod.GET,
      header: {
        'Content-Type': 'application/json;charset=utf-8',
        'Authorization': `Bearer ${token}`
      },
      expectDataType: http.HttpDataType.STRING,
      connectTimeout: 10000,
      readTimeout: 10000
    });

    if (resp.responseCode === 200) {
      const parsed: ApiResponse = JSON.parse(resp.result as string) as ApiResponse;
      const data = parsed.data;
      if (data !== undefined && data !== null) {
        const user: UserInfo = {
          userId: (data['userId'] as string) || '',
          phoneNumber: (data['phoneNumber'] as string) || '',
          nickname: (data['nickname'] as string) || '',
          avatar: (data['avatar'] as string) || '',
        };
        return user;
      }
    }
    return null;
  } catch (e) {
    hilog.warn(DOMAIN, TAG, `verifyToken failed: ${JSON.stringify(e)}`);
    return null;
  } finally {
    r.destroy();
  }
}
