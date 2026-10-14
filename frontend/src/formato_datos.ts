export function formatoTamano(bytes: number) {
  if (!Number.isFinite(bytes) || bytes < 0) return 'No disponible'
  if (bytes < 1024) return `${bytes} B`
  const indice = Math.min(Math.floor(Math.log(bytes) / Math.log(1024)), 3)
  return `${(bytes / 1024 ** indice).toLocaleString('es-GT', { maximumFractionDigits: 2 })} ${['B', 'KiB', 'MiB', 'GiB'][indice]}`
}

export function formatoFecha(fecha: string) {
  const valor = new Date(fecha)
  return Number.isNaN(valor.getTime()) ? 'No disponible' : valor.toLocaleString('es-GT', {
    timeZone: 'UTC', year: 'numeric', month: '2-digit', day: '2-digit',
    hour: '2-digit', minute: '2-digit', second: '2-digit', hour12: false,
  })
}

export function formatoAjuste(ajuste: string) {
  return ({ FF: 'FF · Primer ajuste', BF: 'BF · Mejor ajuste', WF: 'WF · Peor ajuste' } as Record<string, string>)[ajuste] || 'No disponible'
}
