require('dotenv').config();

const express = require('express');
const cors = require('cors');
const jwt = require('jsonwebtoken');
const fs = require('fs');
const path = require('path');

const app = express();
const PORT = process.env.PORT || 3000;
const JWT_SECRET = process.env.JWT_SECRET || 'dev_secret_change_in_production';

let pnClient = null;
const hasAK = !!(process.env.ALIBABA_ACCESS_KEY_ID && process.env.ALIBABA_ACCESS_KEY_SECRET);

if (hasAK) {
  try {
    const DypnsapiClient = require('@alicloud/dypnsapi20170525').default;
    const Config = require('@alicloud/openapi-core').$OpenApiUtil.Config;
    pnClient = new DypnsapiClient(new Config({
      accessKeyId: process.env.ALIBABA_ACCESS_KEY_ID,
      accessKeySecret: process.env.ALIBABA_ACCESS_KEY_SECRET,
      endpoint: 'dypnsapi.aliyuncs.com',
    }));
    console.log('[init] dypnsapi client ready');
  } catch (err) {
    console.warn('[init] dypnsapi failed:', err.message);
  }
}

app.use(cors());
app.use(express.json());

const DATA_DIR = path.join(__dirname, 'data');
const USERS_FILE = path.join(DATA_DIR, 'users.json');
const PHONE_REGEX = /^1[3-9]\d{9}$/;
const smsCodes = new Map();

function ensureDataDir() {
  if (!fs.existsSync(DATA_DIR)) fs.mkdirSync(DATA_DIR, { recursive: true });
}

function readUsers() {
  try { if (fs.existsSync(USERS_FILE)) return JSON.parse(fs.readFileSync(USERS_FILE, 'utf-8')); }
  catch (err) { console.error('read users failed:', err.message); }
  return {};
}

function writeUsers(users) {
  ensureDataDir();
  fs.writeFileSync(USERS_FILE, JSON.stringify(users, null, 2), 'utf-8');
}

function findOrCreateUser(phoneNumber) {
  const users = readUsers();
  let user = users[phoneNumber];
  const isNewUser = !user;
  if (!user) {
    user = { userId: `user_${Date.now()}`, phoneNumber, nickname: `用户${phoneNumber.slice(-4)}`, avatar: '', createdAt: new Date().toISOString() };
    users[phoneNumber] = user;
  }
  writeUsers(users);
  return { user, isNewUser };
}

function makeToken(user) {
  return jwt.sign({ userId: user.userId, phoneNumber: user.phoneNumber }, JWT_SECRET, { expiresIn: '7d' });
}

function loginOk(res, user, isNewUser) {
  console.log(`[user] ${isNewUser ? 'register' : 'login'}: ${user.phoneNumber}`);
  res.status(200).json({
    code: 200, message: isNewUser ? '注册并登录成功' : '登录成功',
    data: { user: { userId: user.userId, phoneNumber: user.phoneNumber, nickname: user.nickname, avatar: user.avatar }, token: makeToken(user) },
  });
}

setInterval(() => {
  const now = Date.now();
  for (const [phone, data] of smsCodes) {
    if (data.expiresAt < now) smsCodes.delete(phone);
  }
}, 60_000);

app.post('/api/send-sms', async (req, res) => {
  const { phone_number } = req.body;
  if (!phone_number) return res.status(400).json({ code: 400, message: '手机号不能为空' });
  if (!PHONE_REGEX.test(phone_number)) return res.status(400).json({ code: 400, message: '手机号格式不正确' });

  const existing = smsCodes.get(phone_number);
  if (existing && Date.now() - existing.createdAt < 60_000) {
    return res.status(429).json({ code: 429, message: '发送过于频繁，请60秒后再试' });
  }

  const code = pnClient
    ? String(Math.floor(100000 + Math.random() * 900000))
    : '123456';

  smsCodes.set(phone_number, { code, createdAt: Date.now(), expiresAt: Date.now() + 5 * 60_000 });

  if (pnClient) {
    try {
      const { SendSmsVerifyCodeRequest } = require('@alicloud/dypnsapi20170525');
      const resp = await pnClient.sendSmsVerifyCode(new SendSmsVerifyCodeRequest({
        phoneNumber: phone_number,
        signName: process.env.ALIBABA_SMS_SIGN_NAME,
        templateCode: process.env.ALIBABA_SMS_TEMPLATE_CODE,
        templateParam: JSON.stringify({ code, min: '5' }),
        codeLength: 6,
        validTime: 5,
      }));

      if (!resp.body.success) {
        smsCodes.delete(phone_number);
        throw new Error(resp.body.code + ': ' + resp.body.message);
      }

      console.log(`[sms] sent to ${phone_number}: ${code}`);
      res.status(200).json({ code: 200, message: '验证码发送成功' });
    } catch (err) {
      smsCodes.delete(phone_number);
      console.error('[sms] send failed:', err.message);
      if (err.message.includes('FREQUENCY')) {
        return res.status(429).json({ code: 429, message: '发送过于频繁，请稍后再试' });
      }
      res.status(500).json({ code: 500, message: '短信发送失败，请稍后重试' });
    }
  } else {
    console.log(`[sms] mock to ${phone_number}: ${code}`);
    res.status(200).json({ code: 200, message: '验证码发送成功' });
  }
});

app.post('/api/login-by-sms', (req, res) => {
  const { phone_number, code } = req.body;
  if (!phone_number || !code) return res.status(400).json({ code: 400, message: '手机号和验证码不能为空' });
  if (!PHONE_REGEX.test(phone_number)) return res.status(400).json({ code: 400, message: '手机号格式不正确' });

  const smsData = smsCodes.get(phone_number);
  if (!smsData) return res.status(401).json({ code: 401, message: '请先获取验证码' });
  if (Date.now() > smsData.expiresAt) {
    smsCodes.delete(phone_number);
    return res.status(401).json({ code: 401, message: '验证码已过期，请重新获取' });
  }
  if (smsData.code !== code) return res.status(401).json({ code: 401, message: '验证码错误' });

  smsCodes.delete(phone_number);
  const { user, isNewUser } = findOrCreateUser(phone_number);
  loginOk(res, user, isNewUser);
});

app.post('/api/login-by-mobile', async (req, res) => {
  const { accessToken } = req.body;
  if (!accessToken) return res.status(400).json({ code: 400, message: 'accessToken不能为空' });

  let phoneNumber;
  try {
    if (pnClient) {
      const { GetMobileRequest } = require('@alicloud/dypnsapi20170525');
      const resp = await pnClient.getMobile(new GetMobileRequest({ accessToken }));
      const { code, message, getMobileResultDTO } = resp.body;
      if (code !== 'OK') throw new Error(`${code} - ${message}`);
      phoneNumber = getMobileResultDTO.mobile;
      console.log(`[mobile] got ${phoneNumber}`);
    } else {
      phoneNumber = '13800138000';
      console.log(`[mobile] mock token: ${accessToken} -> ${phoneNumber}`);
    }
  } catch (err) {
    console.error('[mobile] failed:', err.message);
    return res.status(500).json({ code: 500, message: '手机号获取失败，请重试' });
  }

  const { user, isNewUser } = findOrCreateUser(phoneNumber);
  loginOk(res, user, isNewUser);
});

app.get('/api/check-auth', (req, res) => {
  const authHeader = req.headers['authorization'];
  if (!authHeader) return res.status(401).json({ code: 401, message: '未提供Token' });
  const token = authHeader.split(' ')[1];
  if (!token) return res.status(401).json({ code: 401, message: '无效的Token格式' });

  try {
    const decoded = jwt.verify(token, JWT_SECRET);
    const users = readUsers();
    const user = users[decoded.phoneNumber];
    if (!user) return res.status(401).json({ code: 401, message: '用户不存在' });

    res.status(200).json({
      code: 200, message: 'Token有效',
      data: { userId: user.userId, phoneNumber: user.phoneNumber, nickname: user.nickname, avatar: user.avatar },
    });
  } catch (err) {
    res.status(401).json({ code: 401, message: 'Token无效或已过期' });
  }
});

// ===== 天气转发 =====
const QWEATHER_KEY = process.env.QWEATHER_API_KEY || '';
const QWEATHER_URL = `https://mk3h2t8u9t.re.qweatherapi.com/v7/weather/now?location=101180101&key=${QWEATHER_KEY}`;

app.get('/api/weather', async (_req, res) => {
  try {
    const resp = await fetch(QWEATHER_URL);
    const data = await resp.json();
    console.log('[weather]', resp.status, JSON.stringify(data).substring(0, 200));
    if (resp.ok && data.code === '200' && data.now) {
      res.json({ code: 200, data: { temp: data.now.temp, text: data.now.text, icon: data.now.icon } });
    } else {
      res.status(502).json({ code: 502, message: data.message || '天气服务异常' });
    }
  } catch (err) {
    console.error('[weather]', err.message);
    res.status(502).json({ code: 502, message: '天气服务不可用' });
  }
});

app.post('/api/weather', async (_req, res) => {
  try {
    const resp = await fetch(QWEATHER_URL);
    const data = await resp.json();
    console.log('[weather]', resp.status, JSON.stringify(data).substring(0, 200));
    if (resp.ok && data.code === '200' && data.now) {
      res.json({ code: 200, data: { temp: data.now.temp, text: data.now.text, icon: data.now.icon } });
    } else {
      res.status(502).json({ code: 502, message: data.message || '天气服务异常' });
    }
  } catch (err) {
    console.error('[weather]', err.message);
    res.status(502).json({ code: 502, message: '天气服务不可用' });
  }
});

// ===== 学习报告 & AI =====

const HISTORY_FILE = path.join(DATA_DIR, 'learning_history.json');
const DASHSCOPE_KEY = process.env.DASHSCOPE_API_KEY || '';
const DASHSCOPE_URL = 'https://dashscope.aliyuncs.com/compatible-mode/v1/chat/completions';

function readHistory() {
  try { if (fs.existsSync(HISTORY_FILE)) return JSON.parse(fs.readFileSync(HISTORY_FILE, 'utf-8')); }
  catch (err) { console.error('read history failed:', err.message); }
  return [];
}

function writeHistory(data) {
  ensureDataDir();
  // 只保留最近 5000 条
  const trimmed = data.slice(-5000);
  fs.writeFileSync(HISTORY_FILE, JSON.stringify(trimmed, null, 2), 'utf-8');
}

// 保存历史数据点
app.post('/api/report/history', (req, res) => {
  const { points } = req.body;
  if (!Array.isArray(points)) return res.status(400).json({ code: 400, message: 'points 需为数组' });
  const all = readHistory();
  all.push(...points);
  writeHistory(all);
  res.json({ code: 200, message: 'ok', total: all.length });
});

// 获取历史数据
app.get('/api/report/history', (_req, res) => {
  const all = readHistory();
  res.json({ code: 200, data: all });
});

// AI 分析：优先 DashScope，降级本地规则
app.post('/api/report/analyze', async (req, res) => {
  const { today, yesterday, week } = req.body;
  const t = today || [];
  const y = yesterday || [];
  const total = t.length || 1;
  const focusMin = t.filter(d => d.focusScore >= 60).length;
  const yFocusMin = y.filter(d => d.focusScore >= 60).length;
  const headDown = t.filter(d => d.headPitch < -15).length;
  const badPosture = t.filter(d => d.postureState === 'BadPosture').length;
  const avgSit = t.length > 0 ? Math.round(t.reduce((s, d) => s + (d.sittingMinutes || 0), 0) / t.length) : 0;
  const sedentaryCount = (() => {
    let c = 0, streak = false;
    for (const d of t) { if ((d.sittingMinutes || 0) >= 60 && !streak) { c++; streak = true; } if ((d.sittingMinutes || 0) < 60) streak = false; }
    return c;
  })();
  const normalPct = Math.round(t.filter(d => d.postureState === 'Normal').length / total * 100);

  // 本地规则建议（DashScope 不可用时使用）
  const rules = [];
  let summary = '';
  if (focusMin < 120) rules.push('今日学习时长偏少，建议适当延长专注时间');
  if (headDown / total > 0.3) rules.push('低头时间较多，注意保护颈椎，定时抬头放松');
  if (badPosture / total > 0.2) rules.push('坐姿有待改善，建议调整座椅高度并挺直背部');
  if (sedentaryCount > 4) rules.push('久坐超时次数偏多，建议开启定时站立提醒');
  if (avgSit > 50) rules.push('平均久坐时间偏长，每45分钟起身活动有益健康');
  // 本地降级总结
  const diff = focusMin - yFocusMin;
  summary = `今日累计专注${focusMin}分钟${diff >= 0 ? '，比昨天进步了' + diff + '分钟' : '，比昨天少了' + Math.abs(diff) + '分钟'}。坐姿正常占比${normalPct}%，低头${headDown}分钟。${focusMin >= 120 ? '继续保持这股专注的劲头！' : '明天加把劲，专注力是可以练出来的！'}`;

  if (DASHSCOPE_KEY) {
    try {
      const prompt = `你是学习健康助手AI。根据以下数据给出分析：

- 今日累计专注${focusMin}分钟，昨日${yFocusMin}分钟
- 低头时间累计${headDown}分钟，占比${Math.round(headDown/total*100)}%
- 坐姿正常占比${normalPct}%，不良占比${Math.round(badPosture/total*100)}%
- 平均连续久坐${avgSit}分钟，超时久坐${sedentaryCount}次

请分两部分输出，用"---"分隔：

第一部分：3条简短建议，每条15-40字，分别针对「专注力」「坐姿」「作息节奏」，语气温和鼓励，每行一条不要编号。

第二部分：一段今日学习总结（80-150字），语气温暖真诚，像一位关心你的老师。`;

      const resp = await fetch(DASHSCOPE_URL, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json', 'Authorization': `Bearer ${DASHSCOPE_KEY}` },
        body: JSON.stringify({
          model: 'qwen-turbo',
          messages: [{ role: 'user', content: prompt }],
          max_tokens: 400
        })
      });
      const data = await resp.json();
      if (data.choices && data.choices[0]) {
        const aiMsg = data.choices[0].message.content.trim();
        // 按 --- 分隔建议和总结
        const parts = aiMsg.split('---');
        if (parts.length >= 2) {
          const aiLines = parts[0].split('\n').map(s => s.replace(/^[-\d.]+\s*/, '').trim()).filter(s => s.length > 3);
          aiLines.forEach(s => rules.push(s));
          summary = parts[1].trim();
        } else {
          // 兼容旧格式
          const aiLines = aiMsg.split('\n').map(s => s.replace(/^[-\d.]+\s*/, '').trim()).filter(s => s.length > 3);
          aiLines.forEach(s => rules.push(s));
        }
        console.log('[ai] dashscope:', aiMsg.substring(0, 300));
      }
    } catch (err) {
      console.error('[ai] dashscope error:', err.message);
    }
  }

  res.json({ code: 200, data: { suggestions: rules, summary } });
});

app.listen(PORT, () => {
  console.log(`server started: http://localhost:${PORT}`);
  console.log(`sms: ${pnClient ? 'real' : 'mock'} | ai: ${DASHSCOPE_KEY ? 'dashscope' : 'local'}`);
});
