import { readFileSync, writeFileSync, mkdirSync } from 'node:fs'
import { gzipSync } from 'node:zlib'
import { resolve, dirname } from 'node:path'

const htmlPath = resolve('dist/index.html')
const distGzPath = resolve('dist/index.html.gz')
const fwAssetGzPath = resolve('../components/lan_portal/assets/index.html.gz')

const raw = readFileSync(htmlPath)
const gz = gzipSync(raw, { level: 9 })

writeFileSync(distGzPath, gz)
mkdirSync(dirname(fwAssetGzPath), { recursive: true })
writeFileSync(fwAssetGzPath, gz)

console.log(`index.html: ${raw.length} B -> index.html.gz: ${gz.length} B (${(gz.length / 1024).toFixed(1)} KB)`)
