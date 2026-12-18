import { http } from '@kit.NetworkKit';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { API_BASE_URL } from '../utils/Config';

const DOMAIN = 0x0003;
const TAG = 'WeatherService';

export interface WeatherData {
  temp: string;
  text: string;
  icon: string;
}

function iconToEmoji(code: string): string {
  const c = parseInt(code);
  if (c >= 100 && c <= 103) return '☀️';
  if (c === 104) return '☁️';
  if (c >= 150 && c <= 153) return '🌙';
  if (c >= 300 && c <= 304) return '🌤️';
  if (c >= 305 && c <= 309) return '⛅';
  if (c >= 400 && c <= 407) return '☁️';
  if (c >= 500 && c <= 502) return '🌫️';
  return '🌡️';
}

export async function fetchWeather(): Promise<WeatherData> {
  hilog.info(DOMAIN, TAG, 'fetch');

  const r = http.createHttp();
  try {
    const resp = await r.request(`${API_BASE_URL}/api/weather`, {
      method: http.RequestMethod.GET,
      expectDataType: http.HttpDataType.STRING,
      connectTimeout: 10000,
      readTimeout: 10000
    });

    if (resp.responseCode === 200) {
      const obj = JSON.parse(resp.result as string) as Record<string, Object>;
      const data = obj['data'] as Record<string, string>;
      return { temp: data['temp'], text: data['text'], icon: iconToEmoji(data['icon']) };
    }
    throw new Error(`HTTP ${resp.responseCode}`);
  } catch (e) {
    hilog.error(DOMAIN, TAG, JSON.stringify(e));
    throw new Error('fail');
  } finally {
    r.destroy();
  }
}
