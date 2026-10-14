import { useState } from 'react'
import { useConsulta } from '../hooks/useConsulta'
import { formatoFecha } from '../formato_datos'
import type { Bitmap, RespuestaJournal, RespuestaMontajes, RespuestaPerdida } from '../tipos_api'
import { Icono } from './Icono'
import { EstadoConsulta } from './EstadoConsulta'
import '../styles/explorador.css'

function VistaBitmap({ bitmap, nombre }: { bitmap: Bitmap; nombre: string }) {
  const [completo, setCompleto] = useState(false)
  const datos = completo ? bitmap.data : bitmap.data.slice(0, 512)
  const filas = datos.replaceAll('\0', '·').match(/.{1,64}/g)?.join('\n') || ''
  return <article className="bitmap-card">
    <h3>{nombre}</h3><dl className="bitmap-counts"><div><dt>Total</dt><dd>{bitmap.total}</dd></div>
      <div><dt>Usados · 1</dt><dd>{bitmap.used}</dd></div><div><dt>Libres · 0</dt><dd>{bitmap.free}</dd></div>
      <div><dt>Nulos · \0</dt><dd>{bitmap.nul}</dd></div></dl>
    <pre className="bitmap-data" tabIndex={0} aria-label={`Bitmap de ${nombre}`}>{filas}</pre>
    <span className="bitmap-caption">Mostrando {datos.length} de {bitmap.total} posiciones.</span>
    {bitmap.data.length > 512 && <button className="button button-quiet" onClick={() => setCompleto(!completo)}>
      {completo ? 'Ver primeras 512' : 'Ver bitmap completo'}</button>}
  </article>
}

export function Registros({ idSesion }: { idSesion: string }) {
  const [id, setId] = useState(idSesion)
  const [vista, setVista] = useState<'journal' | 'perdida'>('journal')
  const montajes = useConsulta<RespuestaMontajes>('/api/mounts')
  const lista = montajes.datos?.mounts || []
  const elegido = lista.some(valor => valor.id === id) ? id : ''
  const parametro = new URLSearchParams({ id: elegido })
  const journal = useConsulta<RespuestaJournal>(elegido && vista === 'journal' ? `/api/journaling?${parametro}` : null)
  const perdida = useConsulta<RespuestaPerdida>(elegido && vista === 'perdida' ? `/api/loss-report?${parametro}` : null)
  const consulta = vista === 'journal' ? journal : perdida
  const reporte = perdida.datos
  return <section className="records-view">
    <div className="explorer-heading"><div><h1>Registros<span className="accent-period">.</span></h1>
      <p>Consultas de solo lectura · Fechas en UTC</p></div>
      <button className="button button-secondary" disabled={!elegido || consulta.cargando} onClick={() => void consulta.actualizar()}>
        <Icono nombre="actualizar" tamano={17} className={consulta.cargando ? 'spinning' : ''} />Actualizar</button></div>
    <div className="glass-panel records-panel">
      <div className="records-controls"><label htmlFor="particion-registros">Partición montada</label>
        <div className="partition-field"><select id="particion-registros" value={elegido} disabled={montajes.cargando} onChange={evento => setId(evento.target.value)}>
          <option value="">Selecciona una partición</option>{lista.map(valor => <option value={valor.id} key={valor.id}>{valor.id} · {valor.name}</option>)}</select>
          <button className="icon-button inset-button" aria-label="Actualizar particiones de registros" disabled={montajes.cargando}
            onClick={() => void montajes.actualizar()}><Icono nombre="actualizar" className={montajes.cargando ? 'spinning' : ''} /></button></div>
      </div>
      <EstadoConsulta cargando={montajes.cargando} error={montajes.error} vacio={Boolean(montajes.datos) && lista.length === 0} mensaje="No hay particiones montadas." />
      <div className="record-tabs" role="tablist" aria-label="Tipo de registro" onKeyDown={evento => {
        if (['ArrowLeft', 'ArrowRight', 'Home', 'End'].includes(evento.key)) {
          evento.preventDefault()
          const destino = evento.key === 'Home' ? 'journal' : evento.key === 'End' ? 'perdida' : vista === 'journal' ? 'perdida' : 'journal'
          setVista(destino)
          document.getElementById(destino === 'journal' ? 'tab-journal' : 'tab-perdida')?.focus()
        }
      }}>
        <button role="tab" id="tab-journal" tabIndex={vista === 'journal' ? 0 : -1} aria-selected={vista === 'journal'} aria-controls="panel-journal"
          className={vista === 'journal' ? 'active' : ''} onClick={() => setVista('journal')}>Journaling</button>
        <button role="tab" id="tab-perdida" tabIndex={vista === 'perdida' ? 0 : -1} aria-selected={vista === 'perdida'} aria-controls="panel-perdida"
          className={vista === 'perdida' ? 'active' : ''} onClick={() => setVista('perdida')}>Bitmaps de LOSS</button>
      </div>
      <div role="tabpanel" id={vista === 'journal' ? 'panel-journal' : 'panel-perdida'} aria-labelledby={vista === 'journal' ? 'tab-journal' : 'tab-perdida'} aria-busy={consulta.cargando}>
        {!elegido && !montajes.cargando && <p className="query-state">Selecciona una partición para consultar sus registros.</p>}
        {elegido && <EstadoConsulta cargando={consulta.cargando} error={consulta.error} />}
        {vista === 'journal' && journal.datos && <>
          <div className="journal-summary"><span>{journal.datos.count} de {journal.datos.capacity} registros · {journal.datos.id}</span>
            <span>UTC</span></div>
          <EstadoConsulta cargando={false} error="" vacio={journal.datos.records.length === 0} mensaje="No hay operaciones registradas." />
          {journal.datos.records.length > 0 && <div className="journal-scroll" tabIndex={0} aria-label="Tabla de journaling"><table className="journal-table">
            <thead><tr><th>N.º</th><th>Operación</th><th>Ruta</th><th>Contenido</th><th>Fecha y hora · UTC</th></tr></thead>
            <tbody>{journal.datos.records.map((valor, indice) => <tr key={`${valor.number}:${indice}`}>
              <td>{valor.number}</td><td><span className="operation-label">{valor.operation}</span></td>
              <td><code>{valor.path || '—'}</code></td><td><pre>{valor.content || '—'}</pre></td><td>{formatoFecha(valor.date)}</td>
            </tr>)}</tbody></table></div>}
        </>}
        {vista === 'perdida' && reporte && <div className="loss-report" key={reporte.id}>
          <div className="bitmap-legend"><span>1 = usado</span><span>0 = libre</span><span>· = byte nulo (\0)</span></div>
          <div className="bitmap-stages"><section><h2>Antes de LOSS</h2>
            <VistaBitmap bitmap={reporte.before.inodes} nombre="Inodos antes" /><VistaBitmap bitmap={reporte.before.blocks} nombre="Bloques antes" /></section>
            <section><h2>Después de LOSS</h2><VistaBitmap bitmap={reporte.after.inodes} nombre="Inodos después" />
              <VistaBitmap bitmap={reporte.after.blocks} nombre="Bloques después" /></section></div>
          <p className="bitmap-caption">El reporte permanece disponible mientras el backend mantenga el montaje y su registro de LOSS.</p>
        </div>}
      </div>
    </div>
  </section>
}
