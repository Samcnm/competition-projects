import { preferences } from '@kit.ArkData';
import { hilog } from '@kit.PerformanceAnalysisKit';

const DOMAIN = 0x0002;
const TAG = 'StorageHelper';
const STORE_NAME = 'smart_desk_login';

export interface LoginState {
  token: string;
  phone: string;
  expireAt: number;
}

async function getStore(): Promise<preferences.Preferences> {
  const context = getContext();
  return await preferences.getPreferences(context, STORE_NAME);
}

export async function saveLoginState(token: string, phone: string, expireAt: number): Promise<void> {
  try {
    const store = await getStore();
    await store.put('token', token);
    await store.put('phone', phone);
    await store.put('expireAt', expireAt);
    await store.flush();
    hilog.info(DOMAIN, TAG, `Login state saved: phone=${phone}, expireAt=${expireAt}`);
  } catch (e) {
    hilog.error(DOMAIN, TAG, `Save login state failed: ${JSON.stringify(e)}`);
  }
}

export async function getLoginState(): Promise<LoginState | null> {
  try {
    const store = await getStore();
    const token = await store.get('token', '') as string;
    const phone = await store.get('phone', '') as string;
    const expireAt = await store.get('expireAt', 0) as number;
    if (token !== '' && phone !== '') {
      return { token, phone, expireAt };
    }
    return null;
  } catch (e) {
    hilog.error(DOMAIN, TAG, `Get login state failed: ${JSON.stringify(e)}`);
    return null;
  }
}

export async function clearLoginState(): Promise<void> {
  try {
    const store = await getStore();
    await store.delete('token');
    await store.delete('phone');
    await store.delete('expireAt');
    await store.flush();
    hilog.info(DOMAIN, TAG, 'Login state cleared');
  } catch (e) {
    hilog.error(DOMAIN, TAG, `Clear login state failed: ${JSON.stringify(e)}`);
  }
}

export async function saveAvatar(avatar: string): Promise<void> {
  try {
    const store = await getStore();
    await store.put('avatar', avatar);
    await store.flush();
  } catch (e) {
    hilog.error(DOMAIN, TAG, `Save avatar failed`);
  }
}

export async function getAvatar(): Promise<string> {
  try {
    const store = await getStore();
    return await store.get('avatar', '') as string;
  } catch (e) {
    return '';
  }
}

export async function isLoggedIn(): Promise<boolean> {
  const state = await getLoginState();
  if (state === null) {
    return false;
  }
  return Date.now() < state.expireAt;
}
