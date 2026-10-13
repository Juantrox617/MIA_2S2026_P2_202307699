import { urlBackend } from '../conexion_api'

export async function solicitarAPI<T>(ruta: string, opciones: RequestInit = {}): Promise<T> {
  const respuesta = await fetch(`${urlBackend}${ruta}`, { cache: 'no-store', ...opciones })
  const datos: unknown = await respuesta.json()
  if (!datos || typeof datos !== 'object' || !('success' in datos) || typeof datos.success !== 'boolean') {
    throw new Error('El servidor devolvió una respuesta inesperada.')
  }
  return datos as T
}

export function enviarJSON<T>(ruta: string, datos?: unknown): Promise<T> {
  return solicitarAPI<T>(ruta, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: datos === undefined ? undefined : JSON.stringify(datos),
  })
}
