import { useCallback, useEffect, useRef, useState } from 'react'
import { solicitarAPI } from '../api/solicitudes'

type Resultado = { success: boolean; message?: string }
type Consulta<T> = { ruta: string | null; datos: T | null; error: string; cargando: boolean }

export function useConsulta<T extends Resultado>(ruta: string | null) {
  const [estado, setEstado] = useState<Consulta<T>>({ ruta: null, datos: null, error: '', cargando: false })
  const numeroConsulta = useRef(0)
  const controlador = useRef<AbortController | null>(null)
  const cancelar = useCallback(() => {
    ++numeroConsulta.current
    controlador.current?.abort()
  }, [])
  const actualizar = useCallback(async () => {
    cancelar()
    if (!ruta) return
    const numero = numeroConsulta.current
    const abortar = new AbortController()
    controlador.current = abortar
    setEstado({ ruta, datos: null, error: '', cargando: true })
    try {
      const datos = await solicitarAPI<T>(ruta, { signal: abortar.signal })
      if (!datos.success) throw new Error(datos.message || 'No fue posible consultar los datos.')
      if (numero === numeroConsulta.current) setEstado({ ruta, datos, error: '', cargando: false })
    } catch (error) {
      if (numero === numeroConsulta.current && !abortar.signal.aborted) {
        const mensaje = error instanceof TypeError ? 'No fue posible conectar con el backend.'
          : error instanceof Error ? error.message : 'Error de conexión.'
        setEstado({ ruta, datos: null, error: mensaje, cargando: false })
      }
    }
  }, [ruta, cancelar])
  useEffect(() => {
    const inicial = window.setTimeout(() => void actualizar(), 0)
    return () => { window.clearTimeout(inicial); cancelar() }
  }, [actualizar, cancelar])
  const vigente = estado.ruta === ruta ? estado : { datos: null, error: '', cargando: Boolean(ruta) }
  return { ...vigente, actualizar }
}
