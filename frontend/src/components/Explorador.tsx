import { useEffect, useState } from 'react'
import { useConsulta } from '../hooks/useConsulta'
import { formatoAjuste, formatoFecha, formatoTamano } from '../formato_datos'
import type { Entrada, Particion, RespuestaDiscos, RespuestaExplorador, RespuestaParticiones, SesionUsuario } from '../tipos_api'
import { Icono } from './Icono'
import { EstadoConsulta } from './EstadoConsulta'
import '../styles/explorador.css'

function DetallesEntrada({ entrada }: { entrada: Entrada }) {
  return <dl className="entry-details">
    <div><dt>Permisos</dt><dd><code>{entrada.permissions}</code></dd></div>
    <div><dt>Tamaño</dt><dd>{formatoTamano(entrada.size_bytes)} · {entrada.size_bytes} bytes</dd></div>
    <div><dt>Propietario / grupo</dt><dd>UID {entrada.uid} / GID {entrada.gid}</dd></div>
    <div><dt>Inodo</dt><dd>{entrada.inode}</dd></div>
    <div><dt>Creación · UTC</dt><dd>{formatoFecha(entrada.created_at)}</dd></div>
    <div><dt>Modificación · UTC</dt><dd>{formatoFecha(entrada.modified_at)}</dd></div>
    <div><dt>Último acceso · UTC</dt><dd>{formatoFecha(entrada.accessed_at)}</dd></div>
    <div><dt>Tipo</dt><dd>{entrada.type === 'directory' ? 'Carpeta' : 'Archivo'}</dd></div>
  </dl>
}

export function Explorador({ sesion, comprobarSesion }: { sesion: SesionUsuario; comprobarSesion: () => Promise<void> }) {
  const [disco, setDisco] = useState<string | null>(null)
  const [particion, setParticion] = useState<Particion | null>(null)
  const [ruta, setRuta] = useState('/')
  const discos = useConsulta<RespuestaDiscos>(!disco ? '/api/disks' : null)
  const particiones = useConsulta<RespuestaParticiones>(disco && !particion ? `/api/partitions?${new URLSearchParams({ disk: disco })}` : null)
  const archivos = useConsulta<RespuestaExplorador>(particion ? `/api/explorer?${new URLSearchParams({ id: particion.id, path: ruta })}` : null)
  const consulta = particion ? archivos : disco ? particiones : discos
  const entrada = archivos.datos?.entry
  const componentes = (entrada?.path || ruta).split('/').filter(Boolean)
  const rutaPadre = '/' + componentes.slice(0, -1).join('/')
  const nombresTipo: Record<string, string> = { P: 'Primaria', E: 'Extendida', L: 'Lógica' }
  useEffect(() => {
    if (consulta.error) void comprobarSesion()
  }, [consulta.error, comprobarSesion])

  const abrirParticion = (valor: Particion) => {
    setRuta('/')
    setParticion(valor)
  }
  const volverDiscos = () => { setDisco(null); setParticion(null); setRuta('/') }
  const volverParticiones = () => { setParticion(null); setRuta('/') }
  const titulo = particion ? entrada?.name || (ruta === '/' ? 'Raíz' : ruta.split('/').pop()) : disco ? 'Particiones' : 'Discos'
  const listado = archivos.datos?.entries

  return <section className="explorer-view">
    <div className="explorer-heading"><div><h1>Explorador<span className="accent-period">.</span></h1>
      <p><Icono nombre="candado" tamano={14} />Solo lectura · {sesion.user} · {sesion.mount_id}</p></div>
      <button className="button button-secondary" disabled={consulta.cargando} onClick={() => void consulta.actualizar()}>
        <Icono nombre="actualizar" className={consulta.cargando ? 'spinning' : ''} tamano={17} />Actualizar</button></div>
    <nav className="explorer-breadcrumbs" aria-label="Ruta del explorador">
      <button onClick={volverDiscos} disabled={!disco}>Discos</button>
      {disco && <><span>/</span><button onClick={volverParticiones} disabled={!particion}>{disco.split('/').pop()}</button></>}
      {particion && <><span>/</span><button onClick={() => setRuta('/')} disabled={ruta === '/'}>{particion.name} · /</button>
        {componentes.map((nombre, indice) => <span className="breadcrumb-segment" key={indice}><span>/</span>
          <button disabled={indice === componentes.length - 1} onClick={() => setRuta('/' + componentes.slice(0, indice + 1).join('/'))}>{nombre}</button></span>)}</>}
    </nav>
    <div className="glass-panel explorer-panel" aria-busy={consulta.cargando}>
      <div className="explorer-toolbar"><h2>{titulo}</h2><span className="readonly-label">{archivos.datos?.filesystem || 'Solo lectura'}</span>
        {particion && <button className="button button-quiet" disabled={ruta === '/' || consulta.cargando} onClick={() => setRuta(rutaPadre)}>
          <Icono nombre="volver" tamano={16} />Carpeta superior</button>}</div>
      <EstadoConsulta cargando={consulta.cargando} error={consulta.error} />
      {!disco && discos.datos && <>
        <EstadoConsulta cargando={false} error="" vacio={discos.datos.disks.length === 0} mensaje="No hay discos registrados. Créalo o móntalo desde la consola." />
        <div className="disk-grid">{discos.datos.disks.map(valor => <article className={`disk-card ${valor.available ? '' : 'unavailable'}`} key={valor.path}>
          <div className="disk-card-heading"><span className="large-icon"><Icono nombre="disco" tamano={27} /></span>
            <span className={`state-label ${valor.available ? 'available' : ''}`}>{valor.available ? 'Disponible' : 'No disponible'}</span></div>
          <h3>{valor.name}</h3><p className="disk-path">{valor.path}</p>
          {valor.available ? <dl className="card-details"><div><dt>Capacidad</dt><dd>{formatoTamano(valor.size_bytes)} · {valor.size_bytes} bytes</dd></div>
            <div><dt>Ajuste</dt><dd>{formatoAjuste(valor.fit)}</dd></div><div><dt>Particiones montadas</dt><dd>{valor.mounted_partitions}</dd></div>
            <div><dt>Creación · UTC</dt><dd>{formatoFecha(valor.created_at)}</dd></div><div><dt>Firma</dt><dd>{valor.signature}</dd></div></dl>
            : <p className="form-error">{valor.message}</p>}
          <button className="button button-secondary" disabled={!valor.available} onClick={() => setDisco(valor.path)}>Ver particiones<Icono nombre="flecha" tamano={16} /></button>
        </article>)}</div>
      </>}
      {disco && !particion && particiones.datos && <>
        <EstadoConsulta cargando={false} error="" vacio={particiones.datos.disk.partitions.length === 0} mensaje="Este disco no tiene particiones." />
        <div className="disk-grid">{particiones.datos.disk.partitions.map((valor, indice) => <article className="disk-card partition-card" key={`${valor.start}:${indice}`}>
          <div className="disk-card-heading"><span className="feature-icon"><Icono nombre="servidor" /></span>
            <span className={`state-label ${valor.mounted ? 'available' : ''}`}>{valor.mounted ? 'Montada' : 'Sin montar'}</span></div>
          <h3>{valor.name}</h3><dl className="card-details"><div><dt>Tamaño</dt><dd>{formatoTamano(valor.size_bytes)} · {valor.size_bytes} bytes</dd></div>
            <div><dt>Ajuste</dt><dd>{formatoAjuste(valor.fit)}</dd></div><div><dt>Tipo</dt><dd>{nombresTipo[valor.type] || valor.type}</dd></div>
            <div><dt>Sistema</dt><dd>{valor.filesystem || 'Sin formato válido'}</dd></div><div><dt>Identificador</dt><dd>{valor.id || 'Sin montaje'}</dd></div>
            <div><dt>Inicio</dt><dd>{valor.start} bytes</dd></div>{valor.parent && <div><dt>Partición padre</dt><dd>{valor.parent}</dd></div>}</dl>
          {!valor.can_explore && <p className="partition-notice">{!valor.mounted ? 'Monta esta partición desde la consola.' : valor.id !== sesion.mount_id
            ? 'Inicia sesión en esta partición para acceder.' : 'La partición no tiene un sistema de archivos válido.'}</p>}
          <button className="button button-secondary" disabled={!valor.can_explore} onClick={() => abrirParticion(valor)}>Abrir raíz<Icono nombre="flecha" tamano={16} /></button>
        </article>)}</div>
      </>}
      {particion && entrada && <>
        <details className="metadata-panel"><summary>Información de {entrada.type === 'directory' ? 'la carpeta' : 'el archivo'} · Permisos {entrada.permissions}</summary>
          <DetallesEntrada entrada={entrada} /></details>
        {entrada.type === 'directory' ? <>
          <EstadoConsulta cargando={false} error="" vacio={listado?.length === 0} mensaje="Esta carpeta está vacía." />
          <div className="entry-list">{listado?.map(valor => <article className={`entry-row ${valor.readable ? '' : 'entry-locked'}`} key={valor.path}>
            <span className="entry-icon"><Icono nombre={valor.type === 'directory' ? 'carpeta' : 'archivo'} tamano={23} /></span>
            <div className="entry-main"><button className="entry-name" disabled={!valor.readable} onClick={() => setRuta(valor.path)}>{valor.name}</button>
              <span>{valor.type === 'directory' ? 'Carpeta' : 'Archivo'} · {formatoTamano(valor.size_bytes)} · UID {valor.uid} / GID {valor.gid}</span></div>
            <div className="entry-permissions"><code>{valor.permissions}</code><small>Permisos</small></div>
            <div className="entry-date"><span>{formatoFecha(valor.modified_at)}</span><small>Modificación · UTC</small></div>
            <button className="entry-access" disabled={!valor.readable} onClick={() => setRuta(valor.path)}
              aria-label={valor.readable ? `Abrir ${valor.name}` : `${valor.name}: sin permiso de lectura`}>
              <Icono nombre={valor.readable ? 'flecha' : 'candado'} tamano={16} /></button>
            <details className="entry-extra"><summary>Detalles{!valor.readable && ' · Sin lectura'}</summary><DetallesEntrada entrada={valor} /></details>
          </article>)}</div>
        </> : <div className="file-content"><h3>Contenido · Solo lectura</h3>
          {archivos.datos?.content === '' ? <p className="query-state">Este archivo está vacío.</p> : <pre tabIndex={0}>{archivos.datos?.content}</pre>}</div>}
      </>}
    </div>
  </section>
}
