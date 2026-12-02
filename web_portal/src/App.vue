<script setup>
import { ref, onMounted, nextTick } from 'vue'
import { framesToRgb565Bytes, imageToDitheredRgba } from './utils/rgb565.js'

const activeTab = ref('studio')
const toast = ref('')
const showToast = (msg) => {
  toast.value = msg
  setTimeout(() => { if (toast.value === msg) toast.value = '' }, 2600)
}

/* ---- Shared Status & Lists ---- */
const status = ref({ bat_pct: 0, charging: false, tf_free_mb: 0, fw_ver: '1.0.0', sticker_cnt: 0, ip: '' })
const stickers = ref([])

async function fetchStatus() {
  try {
    const r = await fetch('/api/status')
    if (r.ok) status.value = await r.json()
  } catch {}
}

async function fetchStickers() {
  try {
    const r = await fetch('/api/stickers')
    if (r.ok) stickers.value = await r.json()
  } catch {}
}

/* ---- Tab 1: Sticker Canvas Studio ---- */
const palette = ['#f97316', '#ef4444', '#facc15', '#22c55e', '#38bdf8', '#a855f7', '#ffffff', '#1e293b', 'ERASE']
const selectedColor = ref('#f97316')
const gridSize = 16
const outSize = ref(48)
const frames = ref([new Array(gridSize * gridSize).fill('')])
const curFrame = ref(0)
const stickerId = ref('my_cat')
const stickerName = ref('像素小猫')
const stickerPinyin = ref('xiǎo māo')
const stickerFps = ref(6)
const customPhotoRgba = ref(null)
const boardCanvas = ref(null)
let isDrawing = false

function drawGridPreview() {
  const cvs = boardCanvas.value
  if (!cvs) return
  const ctx = cvs.getContext('2d')
  const px = cvs.width / gridSize
  const data = frames.value[curFrame.value]
  for (let y = 0; y < gridSize; y++) {
    for (let x = 0; x < gridSize; x++) {
      const col = data[y * gridSize + x]
      if (!col) {
        ctx.fillStyle = (x + y) % 2 === 0 ? '#1e293b' : '#0f172a'
      } else {
        ctx.fillStyle = col
      }
      ctx.fillRect(x * px, y * px, px, px)
    }
  }
}

function paintAt(ev) {
  const cvs = boardCanvas.value
  if (!cvs) return
  const rect = cvs.getBoundingClientRect()
  const cx = ev.touches ? ev.touches[0].clientX : ev.clientX
  const cy = ev.touches ? ev.touches[0].clientY : ev.clientY
  const gx = Math.floor(((cx - rect.left) / rect.width) * gridSize)
  const gy = Math.floor(((cy - rect.top) / rect.height) * gridSize)
  if (gx < 0 || gx >= gridSize || gy < 0 || gy >= gridSize) return
  customPhotoRgba.value = null
  frames.value[curFrame.value][gy * gridSize + gx] = selectedColor.value === 'ERASE' ? '' : selectedColor.value
  drawGridPreview()
}

function addFrame() {
  if (frames.value.length >= 8) return
  frames.value.push([...frames.value[curFrame.value]])
  curFrame.value = frames.value.length - 1
  nextTick(drawGridPreview)
}

function clearFrame() {
  customPhotoRgba.value = null
  frames.value[curFrame.value].fill('')
  drawGridPreview()
}

function onPickPhoto(e) {
  const file = e.target.files?.[0]
  if (!file) return
  const img = new Image()
  img.onload = () => {
    customPhotoRgba.value = imageToDitheredRgba(img, outSize.value, outSize.value)
    showToast(`已裁切抖动为 ${outSize.value}×${outSize.value}`)
  }
  img.src = URL.createObjectURL(file)
}

function rasterizeGridToRgba(grid, targetSize) {
  const rgba = new Uint8ClampedArray(targetSize * targetSize * 4)
  const scale = targetSize / gridSize
  for (let y = 0; y < targetSize; y++) {
    for (let x = 0; x < targetSize; x++) {
      const gx = Math.floor(x / scale)
      const gy = Math.floor(y / scale)
      const hex = grid[gy * gridSize + gx]
      const idx = (y * targetSize + x) * 4
      if (!hex) {
        rgba[idx + 3] = 0
      } else {
        rgba[idx + 0] = parseInt(hex.slice(1, 3), 16)
        rgba[idx + 1] = parseInt(hex.slice(3, 5), 16)
        rgba[idx + 2] = parseInt(hex.slice(5, 7), 16)
        rgba[idx + 3] = 255
      }
    }
  }
  return rgba
}

async function uploadSticker() {
  const size = outSize.value
  const rgbaFrames = customPhotoRgba.value
    ? [customPhotoRgba.value]
    : frames.value.map((g) => rasterizeGridToRgba(g, size))
  const bytes = framesToRgb565Bytes(rgbaFrames, size, size)
  const qs = new URLSearchParams({
    id: stickerId.value.trim() || 'web_art',
    name: stickerName.value.trim() || '新贴纸',
    pinyin: stickerPinyin.value.trim() || '',
    w: String(size),
    h: String(size),
    frames: String(rgbaFrames.length),
    fps: String(stickerFps.value),
  })
  const r = await fetch(`/api/sticker/upload?${qs.toString()}`, {
    method: 'POST',
    headers: { 'Content-Type': 'application/octet-stream' },
    body: bytes,
  })
  if (r.ok) {
    showToast(`贴纸已下发 (${bytes.length} B)`)
    fetchStickers()
    fetchStatus()
  } else {
    showToast('下发失败: ' + r.status)
  }
}

async function deleteSticker(id) {
  const r = await fetch('/api/sticker/delete', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ id }),
  })
  if (r.ok) {
    showToast(`已删除 ${id}`)
    fetchStickers()
    fetchStatus()
  }
}

/* ---- Tab 2: Riddle & Voice Commands ---- */
const riddle = ref({ prompt: '绿色的草地', pinyin: 'lǜ sè de cǎo dì', answer: 'lǜ', reward_sticker: 'star_dino' })
const commandsText = ref('')

async function loadConfigs() {
  try {
    const r1 = await fetch('/api/config/riddle')
    if (r1.ok) {
      const j = await r1.json()
      if (j.daily_riddle) riddle.value = j.daily_riddle
    }
    const r2 = await fetch('/api/config/commands')
    if (r2.ok) commandsText.value = JSON.stringify(await r2.json(), null, 2)
  } catch {}
}

async function saveRiddle() {
  const r = await fetch('/api/config/riddle', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ version: 1, daily_riddle: riddle.value }),
  })
  showToast(r.ok ? '暗号已保存并热生效' : '暗号保存失败')
}

async function saveCommands() {
  try {
    JSON.parse(commandsText.value)
  } catch {
    return showToast('词表 JSON 格式有误')
  }
  const r = await fetch('/api/config/commands', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: commandsText.value,
  })
  showToast(r.ok ? '语音词表已更新' : '词表保存失败')
}

/* ---- Tab 3: Audio Library ---- */
const audioDir = ref('stories')
const audioList = ref([])
const audioUploading = ref(false)

async function fetchAudioList() {
  try {
    const r = await fetch(`/api/audio/list?dir=${encodeURIComponent(audioDir.value)}`)
    if (r.ok) audioList.value = await r.json()
  } catch {}
}

async function uploadAudio(e) {
  const file = e.target.files?.[0]
  if (!file) return
  audioUploading.value = true
  try {
    const qs = new URLSearchParams({ dir: audioDir.value, name: file.name })
    const r = await fetch(`/api/audio/upload?${qs.toString()}`, {
      method: 'POST',
      headers: { 'Content-Type': 'application/octet-stream' },
      body: file,
    })
    showToast(r.ok ? `已上传 ${file.name}` : `上传失败 ${r.status}`)
    fetchAudioList()
  } finally {
    audioUploading.value = false
  }
}

/* ---- Tab 4: Settings & OTA ---- */
const settings = ref({ max_vol: 80, night_bl: 25, wifi_ssid: '', wifi_pass: '' })
const otaBusy = ref(false)

async function loadSettings() {
  try {
    const r = await fetch('/api/settings')
    if (r.ok) settings.value = await r.json()
  } catch {}
}

async function saveSettings() {
  const r = await fetch('/api/settings', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify(settings.value),
  })
  showToast(r.ok ? '设备设置已保存至 NVS' : '设置保存失败')
}

async function uploadOta(e) {
  const file = e.target.files?.[0]
  if (!file) return
  otaBusy.value = true
  try {
    const r = await fetch('/api/ota', {
      method: 'POST',
      headers: { 'Content-Type': 'application/octet-stream' },
      body: file,
    })
    showToast(r.ok ? 'OTA 校验成功，设备即将重启' : `OTA 拒绝 (${r.status})`)
  } finally {
    otaBusy.value = false
  }
}

onMounted(() => {
  drawGridPreview()
  fetchStatus()
  fetchStickers()
  loadConfigs()
  fetchAudioList()
  loadSettings()
})
</script>

<template>
  <div class="min-h-screen pb-20 max-w-md mx-auto px-3 pt-3">
    <header class="flex items-center justify-between bg-slate-900/90 border border-slate-800 rounded-2xl px-4 py-3 mb-3">
      <div>
        <h1 class="text-base font-bold text-orange-400">StickerTV 工作台</h1>
        <p class="text-[11px] text-slate-400">IP {{ status.ip || '127.0.0.1' }} · 电量 {{ status.bat_pct }}%</p>
      </div>
      <span class="text-xs px-2.5 py-1 rounded-full bg-slate-800 text-cyan-300 font-mono">v{{ status.fw_ver }}</span>
    </header>

    <div v-if="toast" class="fixed top-4 left-1/2 -translate-x-1/2 z-50 bg-orange-500 text-slate-950 font-semibold text-xs px-4 py-2 rounded-full shadow-lg">
      {{ toast }}
    </div>

    <!-- Tab 1: Sticker Studio -->
    <section v-show="activeTab === 'studio'" class="space-y-3">
      <div class="bg-slate-900 border border-slate-800 rounded-2xl p-3 space-y-3">
        <div class="flex items-center justify-between">
          <span class="text-xs font-semibold text-slate-300">像素画板 ({{ outSize }}×{{ outSize }} RGB565)</span>
          <div class="flex gap-1.5">
            <button @click="addFrame" class="text-[11px] px-2 py-1 rounded bg-slate-800 hover:bg-slate-700">+帧 ({{ curFrame + 1 }}/{{ frames.length }})</button>
            <button @click="clearFrame" class="text-[11px] px-2 py-1 rounded bg-slate-800 hover:bg-slate-700">清空</button>
          </div>
        </div>

        <canvas
          ref="boardCanvas"
          width="256"
          height="256"
          class="w-full aspect-square rounded-xl border border-slate-700 touch-none pixelated cursor-crosshair"
          @mousedown="isDrawing = true; paintAt($event)"
          @mousemove="isDrawing && paintAt($event)"
          @mouseup="isDrawing = false"
          @mouseleave="isDrawing = false"
          @touchstart.prevent="isDrawing = true; paintAt($event)"
          @touchmove.prevent="isDrawing && paintAt($event)"
          @touchend="isDrawing = false"
        />

        <div class="flex flex-wrap gap-1.5">
          <button
            v-for="c in palette"
            :key="c"
            @click="selectedColor = c"
            class="h-7 px-2 rounded-lg text-[11px] font-medium border"
            :class="selectedColor === c ? 'border-white ring-2 ring-orange-400' : 'border-slate-700'"
            :style="c === 'ERASE' ? 'background:#d946ef22;color:#f0abfc' : `background:${c}`"
          >
            {{ c === 'ERASE' ? '透明0xF81F' : '' }}
          </button>
        </div>

        <div class="grid grid-cols-2 gap-2 text-xs">
          <input v-model="stickerId" placeholder="ID (如 cat_01)" class="bg-slate-950 border border-slate-700 rounded-lg px-2.5 py-1.5" />
          <input v-model="stickerName" placeholder="中文名称" class="bg-slate-950 border border-slate-700 rounded-lg px-2.5 py-1.5" />
          <input v-model="stickerPinyin" placeholder="带声调拼音" class="bg-slate-950 border border-slate-700 rounded-lg px-2.5 py-1.5" />
          <label class="flex items-center justify-center bg-slate-800 rounded-lg px-2 py-1.5 cursor-pointer">
            <span>相册转48×48</span>
            <input type="file" accept="image/*" class="hidden" @change="onPickPhoto" />
          </label>
        </div>

        <button @click="uploadSticker" class="w-full py-2.5 rounded-xl bg-orange-500 text-slate-950 font-bold text-sm">
          下发贴纸到 StickerTV
        </button>
      </div>

      <div class="bg-slate-900 border border-slate-800 rounded-2xl p-3 space-y-2">
        <h2 class="text-xs font-semibold text-slate-400">当前贴纸库 ({{ stickers.length }})</h2>
        <div v-for="s in stickers" :key="s.id" class="flex items-center justify-between bg-slate-950 rounded-xl px-3 py-2 text-xs">
          <div>
            <p class="font-semibold">{{ s.name }} <span class="text-slate-500">({{ s.id }})</span></p>
            <p class="text-[11px] text-amber-300">{{ s.pinyin }}</p>
          </div>
          <button @click="deleteSticker(s.id)" class="text-rose-400 px-2 py-1">删除</button>
        </div>
      </div>
    </section>

    <!-- Tab 2: Riddle & Commands -->
    <section v-show="activeTab === 'riddle'" class="space-y-3">
      <div class="bg-slate-900 border border-slate-800 rounded-2xl p-3 space-y-2 text-xs">
        <h2 class="font-semibold text-cyan-300">每日拼音暗号 (riddle.json)</h2>
        <input v-model="riddle.prompt" placeholder="题面 (如 绿色的草地)" class="w-full bg-slate-950 border border-slate-700 rounded-lg px-3 py-2" />
        <input v-model="riddle.pinyin" placeholder="带声调拼音 (lǜ sè de cǎo dì)" class="w-full bg-slate-950 border border-slate-700 rounded-lg px-3 py-2" />
        <div class="grid grid-cols-2 gap-2">
          <input v-model="riddle.answer" placeholder="核心答案" class="bg-slate-950 border border-slate-700 rounded-lg px-3 py-2" />
          <input v-model="riddle.reward_sticker" placeholder="奖励贴纸ID" class="bg-slate-950 border border-slate-700 rounded-lg px-3 py-2" />
        </div>
        <button @click="saveRiddle" class="w-full py-2 rounded-xl bg-cyan-500 text-slate-950 font-bold">保存暗号并热生效</button>
      </div>

      <div class="bg-slate-900 border border-slate-800 rounded-2xl p-3 space-y-2 text-xs">
        <h2 class="font-semibold text-emerald-300">离线语音词表 (commands.json)</h2>
        <textarea v-model="commandsText" rows="6" class="w-full bg-slate-950 border border-slate-700 rounded-lg p-2 font-mono text-[11px]"></textarea>
        <button @click="saveCommands" class="w-full py-2 rounded-xl bg-emerald-500 text-slate-950 font-bold">更新词表</button>
      </div>
    </section>

    <!-- Tab 3: Audio Library -->
    <section v-show="activeTab === 'audio'" class="space-y-3 text-xs">
      <div class="bg-slate-900 border border-slate-800 rounded-2xl p-3 space-y-2">
        <div class="flex gap-2">
          <button @click="audioDir = 'stories'; fetchAudioList()" :class="audioDir === 'stories' ? 'bg-orange-500 text-slate-950' : 'bg-slate-800'" class="flex-1 py-1.5 rounded-lg font-semibold">故事 (/stories)</button>
          <button @click="audioDir = 'recordings'; fetchAudioList()" :class="audioDir === 'recordings' ? 'bg-orange-500 text-slate-950' : 'bg-slate-800'" class="flex-1 py-1.5 rounded-lg font-semibold">录音 (/recordings)</button>
        </div>
        <label class="block text-center py-2.5 rounded-xl bg-slate-800 border border-dashed border-slate-600 cursor-pointer">
          {{ audioUploading ? '4KB 分块写入 TF 卡中...' : '选择 MP3 / WAV 上传至当前目录' }}
          <input type="file" accept=".mp3,.wav,audio/*" class="hidden" @change="uploadAudio" />
        </label>
        <div v-if="!audioList.length" class="text-center text-slate-500 py-4">当前目录暂无音频</div>
        <div v-for="a in audioList" :key="a.name" class="flex justify-between bg-slate-950 rounded-lg px-3 py-2">
          <span>{{ a.name }}</span>
          <span class="text-slate-400">{{ (a.size / 1024).toFixed(1) }} KB</span>
        </div>
      </div>
    </section>

    <!-- Tab 4: Device & OTA -->
    <section v-show="activeTab === 'device'" class="space-y-3 text-xs">
      <div class="bg-slate-900 border border-slate-800 rounded-2xl p-3 grid grid-cols-2 gap-2">
        <div class="bg-slate-950 rounded-xl p-2.5"><p class="text-slate-400">TF 剩余空间</p><p class="text-sm font-bold text-emerald-400">{{ status.tf_free_mb }} MB</p></div>
        <div class="bg-slate-950 rounded-xl p-2.5"><p class="text-slate-400">贴纸数量</p><p class="text-sm font-bold text-orange-400">{{ status.sticker_cnt }} 枚</p></div>
      </div>

      <div class="bg-slate-900 border border-slate-800 rounded-2xl p-3 space-y-2">
        <h2 class="font-semibold text-slate-200">设备参数与 Wi-Fi (NVS)</h2>
        <div class="grid grid-cols-2 gap-2">
          <label>最大音量 (%)<input type="number" v-model.number="settings.max_vol" class="mt-1 w-full bg-slate-950 border border-slate-700 rounded-lg px-2 py-1.5" /></label>
          <label>夜间亮度 (%)<input type="number" v-model.number="settings.night_bl" class="mt-1 w-full bg-slate-950 border border-slate-700 rounded-lg px-2 py-1.5" /></label>
        </div>
        <input v-model="settings.wifi_ssid" placeholder="家庭 Wi-Fi SSID" class="w-full bg-slate-950 border border-slate-700 rounded-lg px-3 py-2" />
        <input v-model="settings.wifi_pass" type="password" placeholder="Wi-Fi 密码" class="w-full bg-slate-950 border border-slate-700 rounded-lg px-3 py-2" />
        <button @click="saveSettings" class="w-full py-2 rounded-xl bg-slate-200 text-slate-950 font-bold">保存至 NVS</button>
      </div>

      <div class="bg-slate-900 border border-slate-800 rounded-2xl p-3 space-y-2">
        <h2 class="font-semibold text-rose-300">无线 OTA 固件升级</h2>
        <label class="block text-center py-2.5 rounded-xl bg-rose-500/20 border border-rose-500/40 text-rose-200 cursor-pointer font-semibold">
          {{ otaBusy ? '正在 4KB 流式写入 OTA 分区...' : '选择 StickerTV-S3.bin 开始升级' }}
          <input type="file" accept=".bin" class="hidden" @change="uploadOta" />
        </label>
      </div>
    </section>

    <!-- Bottom Navigation -->
    <nav class="fixed bottom-0 left-0 right-0 max-w-md mx-auto bg-slate-900/95 border-t border-slate-800 grid grid-cols-4 text-[11px]">
      <button v-for="t in [['studio','贴纸工坊'],['riddle','暗号题库'],['audio','故事音频'],['device','设备OTA']]" :key="t[0]" @click="activeTab = t[0]" class="py-2.5 font-semibold" :class="activeTab === t[0] ? 'text-orange-400' : 'text-slate-400'">
        {{ t[1] }}
      </button>
    </nav>
  </div>
</template>
