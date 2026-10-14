export function EstadoConsulta({ cargando, error, vacio = false, mensaje = 'No hay elementos.' }: {
  cargando: boolean; error: string; vacio?: boolean; mensaje?: string
}) {
  if (cargando) return <div className="query-state" role="status"><span className="spinner" />Consultando…</div>
  if (error) return <p className="form-error query-error" role="alert">{error}</p>
  if (vacio) return <p className="query-state">{mensaje}</p>
  return null
}
