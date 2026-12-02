export const COLORKEY_565 = 0xF81F

export function rgbTo565(r, g, b, isTransparent = false) {
  if (isTransparent || (r === 255 && g === 0 && b === 255)) {
    return COLORKEY_565
  }
  let v = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
  if (v === COLORKEY_565) {
    v ^= 0x0020
  }
  return v
}

/**
 * Convert an array of RGBA ImageData frames into packed little-endian RGB565 bytes.
 * Pixels with alpha < 128 map to ColorKey 0xF81F.
 */
export function framesToRgb565Bytes(framesRgba, width, height) {
  const framePx = width * height
  const out = new Uint8Array(framesRgba.length * framePx * 2)
  const view = new DataView(out.buffer)
  let byteOffset = 0

  for (const rgba of framesRgba) {
    for (let i = 0; i < framePx; i++) {
      const p = i * 4
      const a = rgba[p + 3]
      const v = a < 128 ? COLORKEY_565 : rgbTo565(rgba[p], rgba[p + 1], rgba[p + 2])
      view.setUint16(byteOffset, v, true)
      byteOffset += 2
    }
  }
  return out
}

/**
 * Center-crop & resize an ImageBitmap/HTMLImageElement to targetW x targetH,
 * then apply Floyd-Steinberg 5-6-5 error diffusion dithering.
 */
export function imageToDitheredRgba(img, targetW = 48, targetH = 48) {
  const canvas = document.createElement('canvas')
  canvas.width = targetW
  canvas.height = targetH
  const ctx = canvas.getContext('2d')

  const sw = img.naturalWidth || img.width
  const sh = img.naturalHeight || img.height
  const side = Math.min(sw, sh)
  const sx = Math.floor((sw - side) / 2)
  const sy = Math.floor((sh - side) / 2)

  ctx.clearRect(0, 0, targetW, targetH)
  ctx.drawImage(img, sx, sy, side, side, 0, 0, targetW, targetH)

  const imgData = ctx.getImageData(0, 0, targetW, targetH)
  const data = imgData.data
  const buf = new Float32Array(targetW * targetH * 3)

  for (let i = 0; i < targetW * targetH; i++) {
    buf[i * 3 + 0] = data[i * 4 + 0]
    buf[i * 3 + 1] = data[i * 4 + 1]
    buf[i * 3 + 2] = data[i * 4 + 2]
  }

  const clamp = (x) => (x < 0 ? 0 : x > 255 ? 255 : x)

  for (let y = 0; y < targetH; y++) {
    for (let x = 0; x < targetW; x++) {
      const idx = (y * targetW + x) * 3
      const a = data[(y * targetW + x) * 4 + 3]
      if (a < 128) continue

      const oldR = clamp(buf[idx])
      const oldG = clamp(buf[idx + 1])
      const oldB = clamp(buf[idx + 2])

      const newR = Math.round((oldR * 31) / 255) * (255 / 31)
      const newG = Math.round((oldG * 63) / 255) * (255 / 63)
      const newB = Math.round((oldB * 31) / 255) * (255 / 31)

      data[(y * targetW + x) * 4 + 0] = Math.round(newR)
      data[(y * targetW + x) * 4 + 1] = Math.round(newG)
      data[(y * targetW + x) * 4 + 2] = Math.round(newB)

      const errR = oldR - newR
      const errG = oldG - newG
      const errB = oldB - newB

      const push = (nx, ny, w) => {
        if (nx < 0 || nx >= targetW || ny >= targetH) return
        const ni = (ny * targetW + nx) * 3
        buf[ni + 0] += errR * w
        buf[ni + 1] += errG * w
        buf[ni + 2] += errB * w
      }
      push(x + 1, y, 7 / 16)
      push(x - 1, y + 1, 3 / 16)
      push(x, y + 1, 5 / 16)
      push(x + 1, y + 1, 1 / 16)
    }
  }
  return imgData.data
}
