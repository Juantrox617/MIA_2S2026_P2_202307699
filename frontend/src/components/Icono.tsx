import type { ReactNode } from 'react'

const trazos = {
  consola: <><path d="m5 7 5 5-5 5M13 17h6" /><rect x="2" y="3" width="20" height="18" rx="5" /></>,
  usuario: <><circle cx="12" cy="8" r="4" /><path d="M4 21v-2a8 8 0 0 1 16 0v2" /></>,
  carpeta: <path d="M3 7a3 3 0 0 1 3-3h4l2 3h6a3 3 0 0 1 3 3v8a3 3 0 0 1-3 3H6a3 3 0 0 1-3-3Z" />,
  sol: <><circle cx="12" cy="12" r="4" /><path d="M12 2v2m0 16v2M2 12h2m16 0h2M5 5l1.5 1.5m11 11L19 19M5 19l1.5-1.5m11-11L19 5" /></>,
  luna: <path d="M20.5 13A8.5 8.5 0 0 1 11 3.5 8.5 8.5 0 1 0 20.5 13Z" />,
  cargar: <><path d="M12 16V3m-5 5 5-5 5 5M4 14v5a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2v-5" /></>,
  ejecutar: <path d="m8 4 13 8-13 8Z" />,
  salir: <><path d="M10 4H5a2 2 0 0 0-2 2v12a2 2 0 0 0 2 2h5m4-13 5 5-5 5m-6-5h11" /></>,
  flecha: <path d="M4 12h16m-6-6 6 6-6 6" />,
  actualizar: <path d="M20 7a8 8 0 1 0 0 10M20 3v5h-5" />,
  candado: <><rect x="4" y="10" width="16" height="12" rx="4" /><path d="M8 10V6a4 4 0 0 1 8 0v4m-4 5v3" /></>,
  ojo: <><path d="M2 12s4-7 10-7 10 7 10 7-4 7-10 7S2 12 2 12Z" /><circle cx="12" cy="12" r="3" /></>,
  oculto: <path d="m3 3 18 18M10 5a11 11 0 0 1 2 0c6 0 10 7 10 7a20 20 0 0 1-3 4M6 6a20 20 0 0 0-4 6s4 7 10 7a12 12 0 0 0 5-1" />,
  servidor: <><rect x="3" y="3" width="18" height="7" rx="3" /><rect x="3" y="14" width="18" height="7" rx="3" /><path d="M7 6.5h.01M7 17.5h.01M16 6.5h2M16 17.5h2" /></>,
  check: <path d="m5 12 4 4L19 6" />,
  archivo: <><path d="M14 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V8Zm0 0v6h6M8 13h8m-8 4h5" /></>,
  limpiar: <path d="m4 16 9-12a2 2 0 0 1 3 0l5 4a2 2 0 0 1 0 3L13 21H9Zm2-3 8 7m-1 1h8" />,
  historial: <><circle cx="12" cy="12" r="9" /><path d="M12 7v5l3 2" /></>,
  disco: <><rect x="3" y="3" width="18" height="18" rx="5" /><circle cx="12" cy="10" r="4" /><path d="M6 17h8m3 0h.01" /></>,
  volver: <path d="M20 12H4m6-6-6 6 6 6" />,
} satisfies Record<string, ReactNode>

export type NombreIcono = keyof typeof trazos

export function Icono({ nombre, tamano = 20, className = '' }: {
  nombre: NombreIcono
  tamano?: number
  className?: string
}) {
  return <svg width={tamano} height={tamano} viewBox="0 0 24 24" fill="none"
    stroke="currentColor" strokeWidth="1.7" strokeLinecap="round" strokeLinejoin="round"
    aria-hidden="true" focusable="false" className={className}>{trazos[nombre]}</svg>
}
