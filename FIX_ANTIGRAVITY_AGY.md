# แก้ Bridge อ่านโควต้า Antigravity ไม่ได้หลัง IDE อัปเดต (agy.exe)

วันที่แก้: 2026-10-28 · ไฟล์ที่แก้: `bridge_server.js` (ไฟล์เดียว)

## อาการ

- กล่อง ANTIGRAVITY บนจอไม่อัปเดต และ bridge ขึ้นสถานะ `OFF`
- `/api/quota` ตอบ `ideRunning: false` ทั้งที่เปิด Antigravity IDE อยู่

## สาเหตุ

Antigravity IDE รุ่นใหม่เปลี่ยน process ที่ทำหน้าที่ language server แต่ API ดึงโควต้า
`/exa.language_server_pb.LanguageServerService/RetrieveUserQuotaSummary` ยังเหมือนเดิม

| | รุ่นเก่า | รุ่นใหม่ |
|---|---|---|
| ชื่อ process | `language_server*.exe` | `agy.exe` (อยู่ที่ `%USERPROFILE%\.gemini\bin\agy.exe`) |
| flag ของ token | `--csrf_token <token>` (เว้นวรรค) | `--csrf_token=<token>` (เครื่องหมาย `=`) |
| พอร์ต | พอร์ต LISTENING ของ process | เหมือนเดิม: `--hub-port` ตอบแบบ HTTP ส่วนอีกพอร์ตตอบแบบ HTTPS |

ตัวอย่าง command line ใหม่:

```
C:\Users\<user>\.gemini\bin\agy.exe --hub --hub-port=64814 --app_data_dir=antigravity --csrf_token=xxxxxxxx-xxxx-... --add-dir=...
```

ยังมีปัญหาแฝงอีกจุด: response รุ่นใหม่มีกลุ่ม **"Gemini 4 Argon"** ต่อท้ายรายการ ชื่อกลุ่มมีคำว่า `gemini`
โค้ดเดิมจึงเอาค่าโควต้า Argon ไปเขียนทับ `geminiWeekly` ของกลุ่ม Gemini หลัก

## การแก้ไข (3 จุดใน `bridge_server.js`)

### 1. ฟังก์ชัน `getAntigravityQuotaLive()` ให้ค้นหา `agy.exe` ด้วย

ยังรองรับชื่อเดิม เผื่อเครื่องที่ยังไม่อัปเดต

```diff
-    const psCmd = `Get-CimInstance Win32_Process | Where-Object { $_.Name -like '*language_server*' } | Select-Object ProcessId, CommandLine | ConvertTo-Json`;
+    const psCmd = `Get-CimInstance Win32_Process | Where-Object { $_.Name -like '*language_server*' -or $_.Name -like 'agy*' } | Select-Object ProcessId, CommandLine | ConvertTo-Json`;
```

### 2. regex แกะ csrf token ให้รับได้ทั้งเว้นวรรคและ `=`

```diff
-      const tokenMatch = proc.CommandLine.match(/--csrf_token\s+([a-f0-9-]+)/);
+      const tokenMatch = proc.CommandLine.match(/--csrf_token[=\s]+([a-f0-9-]+)/);
```

### 3. ฟังก์ชัน `processLiveData()`: ให้กลุ่มแรกที่ตรงเป็นฝ่ายได้ค่า กันกลุ่ม Argon เขียนทับ

ก่อนลูป `for (const group of raw.groups)` ให้เพิ่ม:

```js
  // กลุ่มแรกที่ตรงชนะ: รุ่นใหม่มีกลุ่มแยกอย่าง "Gemini 4 Argon" ต่อท้าย ห้ามเขียนทับค่า Gemini หลัก
  const filled = new Set();
  const setSlot = (key, pct, reset) => {
    if (filled.has(key)) return;
    filled.add(key);
    quotaStore[key] = pct;
    quotaStore[key + 'ResetTime'] = reset || null;
  };
```

แล้วแทนบล็อก if/else ที่กำหนดค่า `quotaStore` ภายในลูป bucket ด้วย:

```js
        if (isGemini) {
          setSlot(isWeekly ? 'geminiWeekly' : 'gemini5Hr', pct, bucket.resetTime);
        } else if (isClaude) {
          setSlot(isWeekly ? 'claudeWeekly' : 'claude5Hr', pct, bucket.resetTime);
        }
```

## วิธีนำไปใช้ที่เครื่องอื่น

1. **ทางที่ง่ายที่สุด:** `git pull` ถ้าการแก้นี้ commit และ push ขึ้น repo แล้ว
2. **ถ้าไม่ได้ pull:** แก้ `bridge_server.js` เองตาม 3 จุดข้างบน แล้วเช็ก syntax:
   ```
   node --check bridge_server.js
   ```
3. รีสตาร์ท bridge (ต้องทำทุกครั้งหลังแก้ไฟล์)
   - ถ้ารันผ่าน `start_bridge_hidden.vbs` หรือ Scheduled Task "AIToken Bridge Server":
     ตัว launcher จะสั่งรันใหม่เองเมื่อ node ปิดตัวแบบ error ดังนั้น kill แค่ process node ก็พอ
     ```powershell
     Get-CimInstance Win32_Process | Where-Object { $_.CommandLine -like 'node*bridge_server*' } |
       ForEach-Object { Stop-Process -Id $_.ProcessId -Force }
     ```
     รอประมาณ 3–5 วินาที node จะกลับมาเอง
   - ถ้ารันเองในเทอร์มินัล: กด Ctrl+C แล้วรัน `node bridge_server.js` ใหม่

## วิธีตรวจว่าใช้ได้

1. ดูว่า IDE รุ่นใหม่มี `agy.exe` และดึง token มาได้:
   ```powershell
   Get-CimInstance Win32_Process | Where-Object { $_.Name -like 'agy*' } | Select-Object ProcessId, CommandLine
   ```
2. ดูบรรทัดสถานะท้าย `bridge.log` ต้องขึ้น `ON  | Gemini xx%(xx%) | Claude xx%(xx%) ...` ไม่ใช่ `OFF`
3. เรียก `http://127.0.0.1:5000/api/quota` ต้องได้ `"connected": true` และ `"ideRunning": true`
4. ถ้าจอ ESP32 ไม่เปลี่ยนภายในประมาณ 1 นาที ให้กดรีเซ็ตบอร์ด

## ทดสอบ API ตรง ๆ (สำหรับ debug)

```bash
# แทน <PORT> ด้วยค่า --hub-port และ <TOKEN> ด้วยค่า --csrf_token จาก command line ของ agy.exe
curl -s -X POST "http://127.0.0.1:<PORT>/exa.language_server_pb.LanguageServerService/RetrieveUserQuotaSummary" \
  -H "Content-Type: application/json" -H "x-codeium-csrf-token: <TOKEN>" -d "{}"
```

response ที่ถูกต้องมี `response.groups[]` ประกอบด้วย:

- `Gemini Models` มี bucket `gemini-weekly` และ `gemini-5h`
- `Claude and GPT models` มี bucket `3p-weekly` และ `3p-5h`
- `Gemini 4 Argon` (กลุ่มใหม่ ตอนนี้ bridge ไม่ใช้ค่านี้)

แต่ละ bucket มี `remainingFraction` (0–1) และ `resetTime`

---

# เพิ่มแถว Gemini 4 Argon บนจอ (ต่อจากการแก้ข้างบน)

วันที่แก้: 2026-10-28 · ไฟล์ที่แก้: `bridge_server.js` และ `AIToken.ino`

Antigravity รุ่นใหม่มีโควต้ากลุ่มที่สาม **"Gemini 4 Argon"** แยกออกมา มีเฉพาะรายสัปดาห์ ไม่มีแบบ 5 ชั่วโมง
(bucket `gemini-argon-wtu-weekly`) ตอนนี้ bridge แยกค่ากลุ่มนี้ไว้และส่งไปแสดงเป็นแถวที่ 3 ในแผง ANTIGRAVITY

## ฝั่ง Bridge (`bridge_server.js`)

1. เพิ่มชื่อฟิลด์ `'argonWeekly'` และ `'argonWeeklyReset'` ใน `LOCAL_ANTIGRAVITY_FIELDS`
   เพื่อให้ค่านี้อ่านจาก IDE ในเครื่องตัวเองเสมอ ไม่ mirror มาจาก peer
2. เพิ่มใน `quotaStore`:
   ```js
   argonWeekly: null,          // null = IDE รุ่นนี้ไม่มีกลุ่ม Gemini 4 Argon
   argonWeeklyResetTime: null,
   ```
3. ใน `processLiveData()`: เช็กว่าเป็นกลุ่ม Argon ก่อน เพราะชื่อกลุ่มมีคำว่า gemini ด้วย
   ```js
   const isArgon = name.includes('argon'); // "Gemini 4 Argon" โควต้าแยก มีแค่รายสัปดาห์
   const isGemini = !isArgon && name.includes('gemini');
   ...
   if (isArgon) {
     if (isWeekly) setSlot('argonWeekly', pct, bucket.resetTime);
   } else if (isGemini) {
   ```
4. ใน `buildDynamicResponse()`: คำนวณค่าที่จะส่ง และส่งฟิลด์ใหม่ไปที่จอ
   ```js
   const aWeekly = calculateCountdown(quotaStore.argonWeeklyResetTime);
   const argonWeeklyVal = (quotaStore.argonWeekly === null || quotaStore.argonWeekly === undefined) ? -1
     : (aWeekly.isExpired && quotaStore.argonWeekly < 100) ? 100 : quotaStore.argonWeekly;
   ...
   argonWeekly: argonWeeklyVal, // -1 = ไม่มีกลุ่ม Argon ให้จอซ่อนแถว
   argonWeeklyReset: (argonWeeklyVal >= 0 && argonWeeklyVal < 100) ? aWeekly.short : "",
   ```

ฟิลด์ใหม่ใน `/api/quota`:

| ฟิลด์ | ความหมาย |
|---|---|
| `argonWeekly` | % โควต้า Argon ที่เหลือ (0–100) หรือ `-1` ถ้า IDE ไม่มีกลุ่มนี้ |
| `argonWeeklyReset` | เวลาที่เหลือก่อนรีเซ็ต แบบย่อ เช่น `6d 23h` (ว่างเมื่อเหลือ 100%) |

## ฝั่งจอ TFT (`AIToken.ino`)

1. ปรับ layout: แผง Antigravity สูงขึ้น 6px โดยลดแผง Spark ลง 6px ขอบล่างของจอยังเท่าเดิม
   ```cpp
   const int PANEL_Y[PANELS]  = { 1, 60, 113, 150 };
   const int PANEL_H[PANELS]  = { 56, 50, 34, 88 };
   ```
2. เพิ่มตัวแปร `int argonWeekly = -1; String argonWeeklyReset = "";`
   และอ่านค่าจาก JSON ต่อจากบรรทัดที่อ่าน `claudeWeeklyReset`
3. ใน `drawAntigravityBody()`:
   - เปลี่ยนระยะแถวเป็น `bodyTop + 3`, `+16`, `+29` (เดิม +3 และ +19)
   - เพิ่มแถวที่ 3 `Argon [แถบ] xx% รีเซ็ต` ใช้คอลัมน์เดียวกับแถว Gemini/Claude
     (แถบที่ x=50, ตัวเลข % ที่ x=94, เวลารีเซ็ตที่ x=122) ถ้า `argonWeekly < 0` จะแสดง `-` แทน
   - ข้อความตอน IDE ปิด ขยับเป็น `bodyTop + 13` และ `+27` ให้อยู่กลางแผงที่สูงขึ้น

## นำไปใช้

1. `git pull`
2. รีสตาร์ท bridge ตามขั้นตอนในส่วนแรกของไฟล์นี้
3. Upload `AIToken.ino` ลงบอร์ด ESP32 ใหม่ ต้องอัปโหลดเฟิร์มแวร์ใหม่ด้วยถึงจะเห็นแถว Argon
4. ตรวจ: `/api/quota` ต้องมี `argonWeekly` (เช่น `97`) และจอต้องแสดงแถว `Argon`

---

# Antigravity 2.36: token ย้ายไปไฟล์ daemon + สำรองโควต้า Claude Code เมื่อ peer ค้าง

วันที่แก้: 2026-11-29 · ไฟล์ที่แก้: `bridge_server.js`

## ปัญหา A: Antigravity อ่านค่าไม่ได้อีก (`ideRunning: false`)

### สาเหตุ

Antigravity 2.36 (`lsVersion: "2.36.0"`) **เลิกส่ง `--csrf_token` ทาง command line** ของ `agy.exe` แล้ว
ตอนนี้ส่งผ่าน environment variable `ANTIGRAVITY_CSRF_TOKEN` แทน ซึ่ง process อื่นอ่านไม่ได้
command line ปัจจุบันจึงเหลือแค่:

```
C:\Users\<user>\.gemini\bin\agy.exe --hub --hub-port=55208 --app_data_dir=antigravity --add-dir=...
```

ถ้าเรียก API โดยไม่ส่ง token จะได้ `401 {"code":"unauthenticated","message":"unauthenticated: missing CSRF token"}`

แต่ `agy.exe` เขียนไฟล์ discovery ไว้ให้ ที่ `%USERPROFILE%\.gemini\antigravity\daemon\hub_<httpPort>.json`:

```json
{
  "pid": 11144,
  "httpsPort": 55211,
  "httpPort": 55208,
  "lsVersion": "2.36.0",
  "csrfToken": "b84b121c-...."
}
```

ไฟล์ของ process ที่ปิดไปแล้ว**ไม่ถูกลบ** ในโฟลเดอร์จึงมีไฟล์เก่าค้างอยู่หลายไฟล์

### การแก้ไข

เพิ่มฟังก์ชัน `getAntigravityQuotaFromDaemonFiles()` และให้ `getAntigravityQuotaLive()` เรียกฟังก์ชันนี้ก่อน:

```js
const AG_DAEMON_DIR = path.join(os.homedir(), '.gemini', 'antigravity', 'daemon');

async function getAntigravityQuotaFromDaemonFiles() {
  let files;
  try {
    files = fs.readdirSync(AG_DAEMON_DIR)
      .filter(f => /^hub_\d+\.json$/.test(f))
      .map(f => {
        const full = path.join(AG_DAEMON_DIR, f);
        return { full, mtime: fs.statSync(full).mtimeMs };
      })
      .sort((a, b) => b.mtime - a.mtime)
      .slice(0, 5);
  } catch (e) {
    return null;
  }

  for (const f of files) {
    try {
      const info = JSON.parse(fs.readFileSync(f.full, 'utf8'));
      if (!info.httpPort || !info.csrfToken) continue;
      // process ตายไปแล้ว -> ข้าม (กันยิงพอร์ตที่โปรแกรมอื่นอาจหยิบไปใช้)
      if (info.pid) {
        try { process.kill(info.pid, 0); } catch (e) { if (e.code === 'ESRCH') continue; }
      }
      const result = await fetchFromLS(info.httpPort, info.csrfToken);
      if (result && result.response && result.response.groups) {
        return result.response;
      }
    } catch (e) {}
  }
  return null;
}

async function getAntigravityQuotaLive() {
  const fromDaemon = await getAntigravityQuotaFromDaemonFiles();
  if (fromDaemon) return fromDaemon;
  // ...ด้านล่างเป็นโค้ดเดิม (หา process แล้วแกะ --csrf_token) ไว้รองรับรุ่นเก่า
```

- เรียงไฟล์จากใหม่สุด ลองไม่เกิน 5 ไฟล์
- `process.kill(pid, 0)` ใช้แค่เช็กว่า process ยังอยู่ ไม่ได้ส่ง signal ไปปิดจริง
- ใช้ `httpPort` (HTTP ธรรมดา) เหมือน `fetchFromLS()` เดิม

## ปัญหา B: Claude Code ค้าง เพราะเครื่องหลัก (peer) token หมดอายุ

### สาเหตุ

เครื่องที่ตั้ง `peerBridgeUrl` ใน `bridge.local.json` (โหมด MIRROR) จะคัดลอกค่า `cc*` จากเครื่องหลักเสมอ
ถึงเครื่องหลักจะส่ง `ccStale: true` / `ccError: "token expired (run claude to refresh)"` มา ก็ยังใช้ค่านั้น
จอจึงค้างค่าเก่าจนกว่าจะมีคนเปิด Claude Code ที่เครื่องหลัก

### การแก้ไข (สำรองอัตโนมัติ)

ถ้าเครื่องหลักส่ง `ccStale: true` มา เครื่องนี้จะดึงโควต้าเองด้วย token ของตัวเอง ทั้งสองเครื่องใช้บัญชี Claude เดียวกัน
ถ้าดึงสำเร็จ จะใช้ค่าของเครื่องนี้แทนเฉพาะฟิลด์โควต้า ส่วนยอด token, Codex และ Spark ยัง mirror ตามเดิม

1. เพิ่มรายการฟิลด์ที่สลับได้:
   ```js
   const CC_QUOTA_FIELDS = [
     'ccWeekly', 'cc5Hr', 'ccWeeklySubtext', 'cc5HrSubtext', 'ccWeeklyReset', 'cc5HrReset',
     'ccLastUpdated', 'ccPlanType', 'ccRateLimited', 'ccRateLimitReset', 'ccStale', 'ccError'
   ];
   ```
2. ใน `pollLoop()` หลัง `tryMirrorFromPeer()`:
   ```js
   if (mirrored && peerMirrorData && peerMirrorData.ccStale) {
     await fetchClaudeCodeUsage(); // ยังคุมรอบด้วย CLAUDE_USAGE_INTERVAL (5 นาที)
   }
   ```
3. ใน `buildDynamicResponse()` ตอนเอาค่า peer มาทับ:
   ```js
   const localCc = {};
   for (const k of CC_QUOTA_FIELDS) localCc[k] = result[k];
   Object.assign(result, peerMirrorData);
   if (peerMirrorData.ccStale && !localCc.ccStale && quotaStore.ccLastUpdated) {
     Object.assign(result, localCc);
     result.ccSource = 'self';
   }
   ```
4. บรรทัดสถานะใน log จะขึ้น `[self: peer stale]` แทน `[mirror]` ตอนที่ใช้ค่าสำรอง
   และ `/api/quota` จะมี `"ccSource": "self"`

หมายเหตุ: ทางสำรองนี้ทำงานได้ก็ต่อเมื่อ token ของเครื่องนี้ยังไม่หมดอายุ ถ้าหมดทั้งสองเครื่อง
ต้องเปิด Claude Code (CLI / VS Code / Antigravity extension) บนเครื่องไหนก็ได้ เพื่อ refresh token

## นำไปใช้

1. `git pull`
2. รีสตาร์ท bridge ตามขั้นตอนในส่วนแรกของไฟล์นี้ (ไม่ต้อง upload เฟิร์มแวร์)
3. ตรวจ:
   - `dir %USERPROFILE%\.gemini\antigravity\daemon` ต้องมีไฟล์ `hub_*.json`
   - `/api/quota` ต้องได้ `"ideRunning": true`
   - log ต้องขึ้น `ON | Gemini xx%(xx%) ...`

## ทดสอบ API ตรง ๆ (รุ่น 2.36+)

```bash
# อ่าน httpPort และ csrfToken จากไฟล์ hub_*.json ที่ใหม่สุด
curl -s -X POST "http://127.0.0.1:<httpPort>/exa.language_server_pb.LanguageServerService/RetrieveUserQuotaSummary" \
  -H "Content-Type: application/json" -H "x-codeium-csrf-token: <csrfToken>" -d "{}"
```

---

# จอ TFT: การ์ด SPARK x2, ป้าย STALE และสถานะ AI9700 (ตามจอ eInk)

วันที่แก้: 2026-12-22 · commit `c416d78` · ไฟล์ที่แก้: `AIToken.ino` (ไม่ต้องแก้ bridge)

ต้องใช้ bridge ตั้งแต่ commit `9ab4db7` ขึ้นไป เพราะต้องมีฟิลด์ `spark2*`, `typhoon*`, `sparkKvCache`,
`typhoonKvCache`, `sparkClusterStatus`, `sparkAllTokens` และ `ccStale`

## 1. แผง Spark เปลี่ยนเป็น "SPARK x2"

ปรับให้เหมือนการ์ด SPARK x2 ของจอ eInk ที่ทำงาน ความสูงแผงยังเท่าเดิม (62px, 4 แถว ห่างกันแถวละ 11px)

```
SPARK x2  20:27:44 -R  All: 836k            .1.23/.1.26
S1 RAM: 80% 98G/128G CPU: 1%       [GPU]      GPU 0%
S2 RAM: 19% 23G/128G CPU: 1%       [GPU]      GPU 0%
S1+S2 Qwen3.8-Flash-Next    825k   [KV ]      25 t/s
S2    typhoon-ocr            10k   [KV ]      40 t/s
```

- **หัวแผง:** สถานะ `-A/-R/-X` มาจาก `sparkClusterStatus` ส่วน `All:` มาจาก `sparkAllTokens` และ IP เป็น `.1.23/.1.26`
- **แถวเครื่อง (`drawSparkNodeRow`)**
  - แสดง RAM, CPU และแถบ % GPU
  - ถ้าเครื่องติดต่อไม่ได้ จะขึ้น `Offline / SSH unreachable`
- **แถวโมเดล (`drawSparkModelRow`)**
  - แสดงเครื่องที่รันโมเดล ชื่อโมเดล token วันนี้ แถบ % KV cache และความเร็ว
  - ความเร็วเป็นสีเขียวเมื่อโมเดล Active
  - ถ้าโมเดลไม่ตอบ จะขึ้น `OFFLINE` สีแดง
  - ชื่อโมเดลยาว ๆ จะถูกตัดไม่ให้ชนตัวเลข token
- แถบทุกแถวอยู่คอลัมน์เดียวกัน (`SPARK_BAR_X = 196`, `SPARK_BAR_W = 40`) และค่าทั้งหมดชิดขวาที่ x=310
- **เอาออก:** แถว Docker container, ตัวแปร `sparkContainers` / `ContainerInfo` และยอดประหยัด (`sparkSavedCost`)

ตัวแปรใหม่ (struct แบบเดียวกับจอ eInk):

```cpp
SparkNode sparkS1, sparkS2;          // connected, cpu, ram, gpu, ramRatio
SparkModel sparkQwen, sparkTyphoon;  // name, status, nodes, todayTokens, speed, kvCache
String sparkClusterStatus, sparkAllTokens;
```

| ฟิลด์ใน `/api/quota` | ใช้กับ |
|---|---|
| `sparkConnected/Cpu/Ram/Gpu/RamRatio` | `sparkS1` |
| `spark2Connected/Cpu/Ram/Gpu/RamRatio` | `sparkS2` |
| `sparkModel/Status/TodayTokens/Speed/KvCache`, `qwenNodes` | `sparkQwen` |
| `typhoonModel/Status/TodayTokens/Speed/KvCache`, `typhoonNode` | `sparkTyphoon` |

## 2. Claude Code: ป้าย STALE

ถ้า bridge ส่ง `ccStale: true` มา (ดึงโควต้าไม่ได้ เช่น token หมดอายุ) หัวแผง CLAUDE CODE จะมีป้าย `STALE`
สีส้มชิดขวา บอกว่า % ที่เห็นเป็นค่าเก่าตั้งแต่เวลาที่แสดงอยู่ข้างหน้า ถ้ากำลังติด rate limit อยู่ จะแสดงป้าย `RATE LIMIT` แทน

## 3. AI9700: llama-server ไม่ตอบ

ถ้า SSH เข้าเครื่องได้แต่ `ai9700Status == "Offline"`:

- หัวแผงขึ้น `-X` เหมือนตอนเครื่องปิด
- แถวที่ 3 ขึ้น `llama-server not responding` สีแดง

แถบ slot ใช้คอลัมน์เดียวกับแถบในแผง SPARK x2

## 4. Antigravity: ซ่อนแถว Argon เมื่อไม่มีข้อมูล

ถ้า `argonWeekly < 0` จะไม่วาดแถว Argon เลย เหมือนจอ eInk (เดิมแสดง `-`)

## นำไปใช้

1. `git pull`
2. Upload `AIToken.ino` ลงบอร์ด ใช้ปุ่ม **Upload** (ลูกศร →) หรือ Ctrl+U
   - **อย่ากด Debug** (รูปแมลง) บอร์ด ESP32-D0WD ต่อผ่าน USB-Serial ไม่มี JTAG
     จะขึ้น `OpenOCD: GDB Server Quit Unexpectedly`
   - หรือใช้ arduino-cli ที่มากับ Arduino IDE:
     ```
     "%LOCALAPPDATA%\Programs\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe" compile --fqbn esp32:esp32:esp32 -u -p COM8 .
     ```
     (เปลี่ยน COM8 เป็นพอร์ตของเครื่องนั้น ดูได้ด้วย `arduino-cli board list`)
3. ตรวจ: แผงล่างที่สองต้องขึ้น `SPARK x2` และมี 4 แถว (S1, S2, Qwen, Typhoon)
