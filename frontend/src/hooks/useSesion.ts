import { useCallback, useEffect, useRef, useState } from 'react'
import { solicitarAPI } from '../api/solicitudes'
import type { RespuestaSesion, SesionUsuario } from '../tipos_api'

export function useSesion() {
  const [sesion, setSesion] = useState<SesionUsuario | null>(null)
  const [conectado, setConectado] = useState<boolean | null>(null)
  const [cargando, setCargando] = useState(true)
  const consultaActual = useRef(0)
  const actualizar = useCallback(async () => {
    const consulta = ++consultaActual.current
    try {
      const respuesta = await solicitarAPI<RespuestaSesion>('/api/session')
      if (!respuesta.success || typeof respuesta.authenticated !== 'boolean'
        || respuesta.authenticated !== Boolean(respuesta.session)) throw new Error('Sesión inválida')
      if (consulta === consultaActual.current) {
        setSesion(respuesta.session)
        setConectado(true)
      }
    } catch {
      if (consulta === consultaActual.current) setConectado(false)
    } finally {
      if (consulta === consultaActual.current) setCargando(false)
    }
  }, [])
  const aplicar = useCallback((respuesta: RespuestaSesion) => {
    if (typeof respuesta.authenticated !== 'boolean'
      || respuesta.authenticated !== Boolean(respuesta.session)) throw new Error('Sesión inválida')
    ++consultaActual.current
    setSesion(respuesta.session)
    setConectado(true)
    setCargando(false)
  }, [])
  const cancelar = useCallback(() => { ++consultaActual.current }, [])
  useEffect(() => {
    const comprobar = () => { if (document.visibilityState === 'visible') void actualizar() }
    const inicial = window.setTimeout(comprobar, 0)
    const intervalo = window.setInterval(comprobar, 5000)
    window.addEventListener('focus', comprobar)
    document.addEventListener('visibilitychange', comprobar)
    return () => {
      cancelar()
      window.clearTimeout(inicial)
      window.clearInterval(intervalo)
      window.removeEventListener('focus', comprobar)
      document.removeEventListener('visibilitychange', comprobar)
    }
  }, [actualizar, cancelar])
  return { sesion, conectado, cargando, actualizar, aplicar }
}
