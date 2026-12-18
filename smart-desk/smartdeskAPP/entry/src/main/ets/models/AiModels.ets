/**
 * AI 数据模型
 */

// ---- 历史数据点 ----

export interface DataPoint {
  timestamp: number;   // Unix ms
  focusScore: number;
  headPitch: number;
  sittingMinutes: number;
  illumination: number;
  postureState: string; // Normal | BadPosture | Unseated
}

// ---- 疲劳评估 ----

export interface FatigueFactors {
  focusTrend: number;   // 专注下降得分 (0-40)
  sedentary: number;    // 久坐得分 (0-30)
  headMotion: number;   // 头部波动得分 (0-20)
  lighting: number;     // 光照不足得分 (0-10)
}

export interface FatigueResult {
  score: number;        // 0-100
  level: string;        // 'normal' | 'tired' | 'extreme'
  factors: FatigueFactors;
  suggestion: string;
}

// ---- 每日学习报告 ----

export interface PostureBreakdown {
  normal: number;       // 百分比
  badPosture: number;
  unseated: number;
}

export interface HourlyScore {
  hour: number;         // 0-23
  avgScore: number;
}

export interface BestWindow {
  startHour: number;
  avgScore: number;
}

export interface DailyReport {
  totalFocusMinutes: number;     // focusScore ≥ 60 的分钟数
  hourlyScores: HourlyScore[];
  bestWindow: BestWindow;
  postureBreakdown: PostureBreakdown;
  headDownMinutes: number;       // headPitch < -15° 累计
  sedentaryExceedCount: number;  // 久坐超时次数
  yesterdayDiff: number;         // 与昨日专注分钟差
  suggestions: string[];
}

// ---- 黄金时段 ----

export interface GoldenHour {
  startHour: number;
  avgScore: number;
}

export interface GoldenHoursResult {
  top3: GoldenHour[];
  recommendation: string;
}

// ---- 远程监督 ----

export interface WatchAlert {
  time: string;   // HH:mm
  type: string;   // 离座 | 走神 | 趴桌 | 久坐
}

export interface WatchSnapshot {
  name: string;
  stateText: string;      // 已离座 | 专注学习 | 一般 | 可能走神
  sittingMin: string;
  focusScore: string;
  postureState: string;
  todayFocus: string;     // 今日专注总长
  dazeCount: number;      // 走神次数
  slumpCount: number;     // 趴桌次数
  alerts: WatchAlert[];
}

// ---- 灵敏度 ----

export type Sensitivity = 'low' | 'medium' | 'high';

export interface ThresholdPair {
  tired: number;
  extreme: number;
}

export function getThresholds(sensitivity: Sensitivity): ThresholdPair {
  if (sensitivity === 'high') return { tired: 40, extreme: 60 };
  if (sensitivity === 'low') return { tired: 60, extreme: 80 };
  return { tired: 50, extreme: 70 }; // medium
}
