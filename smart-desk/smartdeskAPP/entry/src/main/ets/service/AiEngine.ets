/**
 * AI 计算引擎 — 纯函数，无副作用
 */
import {
  DataPoint, FatigueResult, DailyReport, PostureBreakdown,
  HourlyScore, BestWindow, GoldenHour, GoldenHoursResult,
  WatchSnapshot, WatchAlert, Sensitivity, getThresholds
} from '../models/AiModels';

// ===== 疲劳预判 =====

export function assessFatigue(
  recentData: DataPoint[],
  sensitivity: Sensitivity
): FatigueResult {
  const thresholds = getThresholds(sensitivity);
  const now = Date.now();

  // 1. 专注下降趋势 (40%)
  const last15m = recentData.filter(d => now - d.timestamp <= 15 * 60_000);
  const prev15m = recentData.filter(d => {
    const t = now - d.timestamp;
    return t > 15 * 60_000 && t <= 30 * 60_000;
  });
  const avgRecent = last15m.length > 0 ? last15m.reduce((s, d) => s + d.focusScore, 0) / last15m.length : 0;
  const avgPrev = prev15m.length > 0 ? prev15m.reduce((s, d) => s + d.focusScore, 0) / prev15m.length : avgRecent;
  const focusDrop = avgPrev > 0 ? Math.max(0, (avgPrev - avgRecent) / avgPrev) : 0;
  const focusTrendScore = Math.round(focusDrop * 40);

  // 2. 连续久坐 (30%)
  const latest = recentData[0];
  const sitMin = latest ? latest.sittingMinutes : 0;
  let sedentaryScore = 0;
  if (sitMin >= 45) sedentaryScore = 30;
  else if (sitMin >= 30) sedentaryScore = 15;

  // 3. 头部波动 (20%)
  const last10 = recentData.slice(0, 10);
  let headScore = 0;
  if (last10.length >= 3) {
    const pitches: number[] = [];
    for (let i = 0; i < last10.length; i++) pitches[i] = last10[i].headPitch;
    const mean = pitches.reduce((a: number, b: number) => a + b, 0) / pitches.length;
    const variance = pitches.reduce((s: number, p: number) => s + (p - mean) * (p - mean), 0) / pitches.length;
    const std = Math.sqrt(variance);
    if (std > 8) headScore = 20;
  }

  // 4. 光照不足 (10%)
  const curIllum = latest ? latest.illumination : 999;
  const lightingScore = curIllum < 100 ? 10 : 0;

  const score = focusTrendScore + sedentaryScore + headScore + lightingScore;

  let level = 'normal';
  if (score >= thresholds.extreme) level = 'extreme';
  else if (score >= thresholds.tired) level = 'tired';

  let suggestion = '';
  if (level === 'extreme') suggestion = '极度疲劳！建议立即休息 10 分钟';
  else if (level === 'tired') suggestion = '有点累了，起来活动一下吧';
  else suggestion = '状态不错，继续保持';

  return {
    score,
    level,
    factors: {
      focusTrend: focusTrendScore,
      sedentary: sedentaryScore,
      headMotion: headScore,
      lighting: lightingScore
    },
    suggestion
  };
}

// ===== 每日学习报告 =====

export function generateReport(
  todayData: DataPoint[],
  yesterdayData: DataPoint[]
): DailyReport {
  // 累计专注分钟
  const focusMinutes = todayData.filter(d => d.focusScore >= 60).length;
  const yFocusMinutes = yesterdayData.filter(d => d.focusScore >= 60).length;
  const diff = focusMinutes - yFocusMinutes;

  // 按时段专注度
  const hourlyMap = new Map<number, number[]>();
  for (const d of todayData) {
    const h = new Date(d.timestamp).getHours();
    if (!hourlyMap.has(h)) hourlyMap.set(h, []);
    hourlyMap.get(h)!.push(d.focusScore);
  }
  const hourlyScores: HourlyScore[] = [];
  hourlyMap.forEach((scores: number[], h: number) => {
    hourlyScores.push({ hour: h, avgScore: Math.round(scores.reduce((a: number, b: number) => a + b, 0) / scores.length) });
  });
  hourlyScores.sort((a, b) => a.hour - b.hour);

  // 最佳 2 小时窗口
  let bestWindow: BestWindow = { startHour: 0, avgScore: 0 };
  for (let h = 0; h <= 22; h++) {
    const w1 = hourlyScores.filter(s => s.hour >= h && s.hour < h + 2);
    if (w1.length > 0) {
      const avg = Math.round(w1.reduce((s, d) => s + d.avgScore, 0) / w1.length);
      if (avg > bestWindow.avgScore) {
        bestWindow = { startHour: h, avgScore: avg };
      }
    }
  }

  // 坐姿占比
  const total = todayData.length || 1;
  const normalCount = todayData.filter(d => d.postureState === 'Normal').length;
  const badCount = todayData.filter(d => d.postureState === 'BadPosture').length;
  const unseatedCount = todayData.filter(d => d.postureState === 'Unseated').length;
  const postureBreakdown: PostureBreakdown = {
    normal: Math.round(normalCount / total * 100),
    badPosture: Math.round(badCount / total * 100),
    unseated: Math.round(unseatedCount / total * 100)
  };

  // 低头时长
  const headDownMinutes = todayData.filter(d => d.headPitch < -15).length;

  // 久坐超时次数（连续 sittingMinutes ≥ 60 算一次）
  let sedentaryExceedCount = 0;
  let streak = false;
  for (const d of todayData) {
    if (d.sittingMinutes >= 60 && !streak) { sedentaryExceedCount++; streak = true; }
    if (d.sittingMinutes < 60) streak = false;
  }

  // 建议
  const suggestions: string[] = [];
  if (focusMinutes < 120) suggestions.push('今日学习时长偏少');
  if (headDownMinutes / total > 0.3) suggestions.push('低头时间较多，保护颈椎');
  if (postureBreakdown.badPosture > 20) suggestions.push('坐姿有待改善');
  if (sedentaryExceedCount > 4) suggestions.push('多次超时久坐，建议开启提醒');
  const minHour = hourlyScores.reduce((m, s) => s.avgScore < m.avgScore ? s : m, hourlyScores[0] || { hour: 0, avgScore: 99 });
  if (minHour.avgScore < 99) suggestions.push(`你在 ${minHour.hour} 点专注度最低，明天轻松任务安排此时`);
  const curIllum = todayData[todayData.length - 1]?.illumination || 999;
  if (curIllum < 100) suggestions.push('环境光偏暗，建议开启自动补光');

  return {
    totalFocusMinutes: focusMinutes,
    hourlyScores,
    bestWindow,
    postureBreakdown,
    headDownMinutes,
    sedentaryExceedCount,
    yesterdayDiff: diff,
    suggestions
  };
}

// ===== 黄金时段 =====

export function findGoldenHours(weeklyData: DataPoint[]): GoldenHoursResult {
  const hourlyMap = new Map<number, number[]>();
  for (const d of weeklyData) {
    const h = new Date(d.timestamp).getHours();
    if (!hourlyMap.has(h)) hourlyMap.set(h, []);
    hourlyMap.get(h)!.push(d.focusScore);
  }
  const goldenHours: GoldenHour[] = [];
  hourlyMap.forEach((scores: number[], h: number) => {
    goldenHours.push({ startHour: h, avgScore: Math.round(scores.reduce((a: number, b: number) => a + b, 0) / scores.length) });
  });
  goldenHours.sort((a, b) => b.avgScore - a.avgScore);
  const top3 = goldenHours.slice(0, 3);

  let recommendation = '';
  if (top3.length >= 2) {
    recommendation = `你的黄金时段是 ${top3[0].startHour}:00-${top3[0].startHour + 1}:00 和 ${top3[1].startHour}:00-${top3[1].startHour + 1}:00` +
      `，建议重要任务安排在这些时段`;
  }

  return { top3, recommendation };
}

// ===== 远程监督 — 状态推断 =====

export function inferStateText(
  seatState: string,
  focusScore: number
): string {
  if (seatState === '0') return '已离座';
  if (focusScore >= 60) return '专注学习';
  if (focusScore >= 30) return '一般';
  return '可能走神';
}

export function buildSnapshot(
  name: string,
  seatState: string,
  sittingMin: string,
  focusScore: string,
  postureState: string,
  todayFocus: string,
  dazeCount: number,
  slumpCount: number,
  alerts: WatchAlert[]
): WatchSnapshot {
  const fs = parseInt(focusScore) || 0;
  return {
    name,
    stateText: inferStateText(seatState, fs),
    sittingMin,
    focusScore,
    postureState,
    todayFocus,
    dazeCount,
    slumpCount,
    alerts
  };
}
