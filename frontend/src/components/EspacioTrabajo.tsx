import { useCallback, useEffect, useRef, useState } from 'react'
import type { ChangeEvent } from 'react'
import { enviarJSON, solicitarAPI } from '../api/solicitudes'
import { Icono } from './Icono'
import { InicioSesion } from './InicioSesion'
import { Explorador } from './Explorador'
import { Registros } from './Registros'
import { useSesion } from '../hooks/useSesion'
import { urlBackend } from '../conexion_api'
import type { Montaje, RespuestaComandos, RespuestaMontajes, RespuestaSesion } from '../tipos_api'

type Vista = 'consola' | 'sesion' | 'explorador' | 'registros'
type Tema = 'claro' | 'oscuro'
type EstadoSalida = 'espera' | 'ejecutando' | 'correcto' | 'error' | 'cancelado'

function temaInicial(): Tema {
  try {
    return localStorage.getItem('extreamfs-tema') === 'oscuro' ? 'oscuro' : 'claro'
  } catch {
    return 'claro'
  }
}

export default function EspacioTrabajo() {
  const [tema, setTema] = useState<Tema>(temaInicial)
  const [vista, setVista] = useState<Vista>('consola')
  const [comandos, setComandos] = useState('')
  const [salida, setSalida] = useState('')
  const [archivo, setArchivo] = useState('')
  const [estadoSalida, setEstadoSalida] = useState<EstadoSalida>('espera')
  const [ejecutando, setEjecutando] = useState(false)
  const [montajes, setMontajes] = useState<Montaje[]>([])
  const [cargandoMontajes, setCargandoMontajes] = useState(false)
  const [enviandoSesion, setEnviandoSesion] = useState(false)
  const [errorSesion, setErrorSesion] = useState('')
  const archivoRef = useRef<HTMLInputElement>(null)
  const lineasRef = useRef<HTMLPreElement>(null)
  const consultaMontajes = useRef(0)
  const { sesion, conectado, cargando, actualizar, aplicar } = useSesion()
  const numeroLineas = comandos.split('\n').length

  useEffect(() => {
    document.documentElement.dataset.tema = tema
    try { localStorage.setItem('extreamfs-tema', tema) } catch { return }
  }, [tema])

  const actualizarMontajes = useCallback(async () => {
    const consulta = ++consultaMontajes.current
    setCargandoMontajes(true)
    try {
      const respuesta = await solicitarAPI<RespuestaMontajes>('/api/mounts')
      if (!respuesta.success || !Array.isArray(respuesta.mounts)) {
        throw new Error(respuesta.message || 'No se pudieron consultar las particiones.')
      }
      if (consulta === consultaMontajes.current) setMontajes(respuesta.mounts)
    } catch {
      if (consulta === consultaMontajes.current) {
        setMontajes([])
        setErrorSesion('No se pudieron consultar las particiones. Comprueba la conexión del backend.')
      }
    } finally { if (consulta === consultaMontajes.current) setCargandoMontajes(false) }
  }, [])

  const cancelarMontajes = useCallback(() => { ++consultaMontajes.current }, [])
  useEffect(() => {
    if (vista === 'sesion' && !sesion) {
      const inicial = window.setTimeout(() => void actualizarMontajes(), 0)
      return () => { window.clearTimeout(inicial); cancelarMontajes() }
    }
  }, [vista, sesion, actualizarMontajes, cancelarMontajes])

  const navegar = (destino: Vista) => {
    setErrorSesion('')
    setVista(destino)
  }

  const iniciarSesion = async (usuario: string, clave: string, id: string) => {
    if (ejecutando || enviandoSesion) return
    setEnviandoSesion(true)
    setErrorSesion('')
    try {
      const respuesta = await enviarJSON<RespuestaSesion>('/api/login', { user: usuario, pass: clave, id })
      aplicar(respuesta)
      if (!respuesta.success) setErrorSesion(respuesta.message)
      else setVista('explorador')
    } catch {
      setErrorSesion('No fue posible conectar con el backend. Intenta nuevamente.')
      await actualizar()
    } finally { setEnviandoSesion(false) }
  }

  const cerrarSesion = async () => {
    if (ejecutando || enviandoSesion) return
    setEnviandoSesion(true)
    setErrorSesion('')
    try {
      const respuesta = await enviarJSON<RespuestaSesion>('/api/logout')
      aplicar(respuesta)
      if (!respuesta.success) setErrorSesion(respuesta.message)
      if (!respuesta.session) setVista('sesion')
    } catch {
      setErrorSesion('No fue posible cerrar la sesión. Comprueba la conexión del backend.')
      await actualizar()
    } finally { setEnviandoSesion(false) }
  }

  const cargarScript = async (evento: ChangeEvent<HTMLInputElement>) => {
    const seleccionado = evento.target.files?.[0]
    if (!seleccionado) return
    try {
      if (!seleccionado.name.toLowerCase().endsWith('.smia')) {
        setSalida('Error: el archivo seleccionado debe tener extensión .smia.')
        setEstadoSalida('error')
        return
      }
      setComandos(await seleccionado.text())
      setArchivo(seleccionado.name)
      setSalida(`Script cargado: ${seleccionado.name}`)
      setEstadoSalida('espera')
    } catch {
      setSalida('Error: no fue posible leer el archivo seleccionado.')
      setEstadoSalida('error')
    } finally { evento.target.value = '' }
  }

  const ejecutarComandos = async () => {
    if (ejecutando || enviandoSesion) return
    if (!comandos.trim()) {
      setSalida('Error: ingresa al menos un comando antes de ejecutar.')
      setEstadoSalida('error')
      return
    }
    setEjecutando(true)
    setEstadoSalida('ejecutando')
    setSalida('Ejecutando comandos…')
    const scriptSolicitado = comandos
    const enviarScript = (confirmar: boolean) => enviarJSON<RespuestaComandos>('/api/commands', {
      script: scriptSolicitado,
      confirm_deletions: confirmar,
    })
    try {
      let resultado = await enviarScript(false)
      if (resultado.requires_confirmation) {
        setSalida(resultado.output)
        if (!window.confirm(`${resultado.output}\n\n¿Deseas continuar?`)) {
          setSalida('Ejecución cancelada: no se realizaron operaciones.')
          setEstadoSalida('cancelado')
          return
        }
        resultado = await enviarScript(true)
      }
      setSalida(resultado.output)
      setEstadoSalida(resultado.success ? 'correcto' : 'error')
    } catch {
      setSalida(`Error: no fue posible conectar con ${urlBackend || 'el backend local'}.`)
      setEstadoSalida('error')
    } finally {
      setEjecutando(false)
      await actualizar()
    }
  }

  const etiquetaSalida = { espera: 'En espera', ejecutando: 'Procesando', correcto: 'Completado',
    error: 'Revisar salida', cancelado: 'Cancelado' }[estadoSalida]

  return <div className="app-layout">
    <div className="ambient-orb ambient-orb-one" aria-hidden="true" />
    <div className="ambient-orb ambient-orb-two" aria-hidden="true" />
    <aside className="sidebar glass-surface">
      <a className="brand" href="#" onClick={evento => { evento.preventDefault(); navegar('consola') }}>
        <span className="brand-mark"><Icono nombre="carpeta" tamano={23} /></span>
        <span>Extream<span className="brand-light">FS</span></span>
      </a>
      <p className="nav-label">ESPACIO DE TRABAJO</p>
      <nav className="navigation" aria-label="Navegación principal">
        <button className={`nav-item ${vista === 'consola' ? 'active' : ''}`}
          aria-current={vista === 'consola' ? 'page' : undefined} onClick={() => navegar('consola')}>
          <Icono nombre="consola" /><span>Consola</span><span className="nav-shortcut">01</span></button>
        <button className={`nav-item ${vista === 'sesion' ? 'active' : ''}`}
          aria-current={vista === 'sesion' ? 'page' : undefined} onClick={() => navegar('sesion')}>
          <Icono nombre="usuario" /><span>Mi sesión</span><span className={`nav-dot ${sesion ? 'online' : ''}`} /></button>
        <button className={`nav-item ${vista === 'explorador' ? 'active' : ''}`}
          aria-current={vista === 'explorador' ? 'page' : undefined} onClick={() => navegar('explorador')}>
          <Icono nombre="carpeta" /><span>Explorador</span></button>
        <button className={`nav-item ${vista === 'registros' ? 'active' : ''}`}
          aria-current={vista === 'registros' ? 'page' : undefined} onClick={() => navegar('registros')}>
          <Icono nombre="historial" /><span>Registros</span></button>
      </nav>
      <div className="sidebar-detail"><span className="sidebar-divider" /><p>PROYECTO 2 · SECCIÓN B</p>
        <span>Manejo e Implementación<br />de Archivos</span></div>
      <div className="sidebar-bottom">
        <button className="connection-card" onClick={() => void actualizar()} title={`${urlBackend || 'Backend local'} · Actualizar conexión`}>
          <Icono nombre="servidor" tamano={18} /><span><strong>Backend</strong>
            <small>{conectado === null ? 'Conectando…' : conectado ? 'Conectado' : 'Sin conexión'}</small></span>
          <span className={`connection-dot ${conectado ? 'online' : conectado === false ? 'offline' : ''}`} /></button>
        <button className="account-card" onClick={() => navegar('sesion')}>
          <span className="avatar">{sesion ? sesion.user.slice(0, 1).toUpperCase() : <Icono nombre="usuario" tamano={17} />}</span>
          <span><strong>{sesion?.user || 'Tu espacio'}</strong><small>{sesion ? `Partición ${sesion.mount_id}` : 'Inicia sesión para continuar'}</small></span>
          <Icono nombre="flecha" tamano={16} /></button>
      </div>
    </aside>

    <main className="main-content">
      <header className="topbar"><span className="breadcrumb">Tu espacio <span>/</span> <strong>
        {{ consola: 'Consola', sesion: 'Mi sesión', explorador: 'Explorador', registros: 'Registros' }[vista]}</strong></span>
        <div className="topbar-actions"><div className="theme-switch" role="group" aria-label="Tema de la interfaz">
          <button className={tema === 'claro' ? 'selected' : ''} onClick={() => setTema('claro')}
            aria-label="Tema claro" aria-pressed={tema === 'claro'} title="Tema claro"><Icono nombre="sol" tamano={17} /></button>
          <button className={tema === 'oscuro' ? 'selected' : ''} onClick={() => setTema('oscuro')}
            aria-label="Tema oscuro" aria-pressed={tema === 'oscuro'} title="Tema oscuro"><Icono nombre="luna" tamano={17} /></button></div>
          {sesion && <button className="button button-quiet topbar-logout" disabled={ejecutando || enviandoSesion}
            onClick={() => void cerrarSesion()} aria-label="Cerrar sesión" title="Cerrar sesión"><Icono nombre="salir" tamano={17} /></button>}
          <button className="session-pill" onClick={() => navegar('sesion')}>
            <span className={`tiny-dot ${sesion ? 'online' : ''}`} />{cargando ? 'Consultando…' : sesion?.user || 'Sin sesión'}</button></div>
      </header>
      {errorSesion && vista !== 'sesion' && <p className="form-error" role="alert">{errorSesion}</p>}

      <div key={vista} className="page-transition">
        {vista === 'consola' && <>
          <section className="page-intro"><div>
            <h1>Tu espacio de trabajo<span className="accent-period">.</span></h1></div>
            <div className="workspace-note"><span className="feature-icon"><Icono nombre="consola" /></span>
              <span>Consola de comandos<small>C++ · EXT2 / EXT3</small></span></div></section>
          <section className="workspace" aria-label="Consola de ExtreamFS">
            <article className="glass-panel console-panel">
              <div className="panel-heading"><div className="panel-title"><span className="panel-icon"><Icono nombre="consola" tamano={18} /></span>
                <div><h2>Comandos</h2><span>Tu próxima instrucción</span></div></div>
                <button className="button button-secondary upload-button" onClick={() => archivoRef.current?.click()} disabled={ejecutando}>
                  <Icono nombre="cargar" tamano={16} /><span>Cargar .smia</span></button>
                <input ref={archivoRef} className="visually-hidden" type="file" accept=".smia,text/plain" onChange={cargarScript} />
              </div>
              <div className="editor-meta"><span className="window-dots" aria-hidden="true"><i /><i /><i /></span>
                <span>{archivo || 'Sin título.smia'}</span><span className="editor-format">SMIA</span></div>
              <div className="editor-body"><pre ref={lineasRef} className="line-numbers" aria-hidden="true">
                {Array.from({ length: numeroLineas }, (_, indice) => indice + 1).join('\n')}</pre>
                <textarea className="console-input" value={comandos} onChange={evento => setComandos(evento.target.value)}
                  onScroll={evento => { if (lineasRef.current) lineasRef.current.scrollTop = evento.currentTarget.scrollTop }}
                  onKeyDown={evento => { if ((evento.ctrlKey || evento.metaKey) && evento.key === 'Enter') {
                    evento.preventDefault(); void ejecutarComandos()
                  } }} readOnly={ejecutando}
                  spellCheck={false} autoCapitalize="off" autoCorrect="off" wrap="off" aria-label="Comandos a ejecutar" />
              </div>
              <div className="panel-footer"><span>{numeroLineas} {numeroLineas === 1 ? 'línea' : 'líneas'}<i />Ctrl + Enter</span>
                <button className="button button-primary" disabled={ejecutando || enviandoSesion} onClick={() => void ejecutarComandos()}>
                  {ejecutando ? <span className="spinner" /> : <Icono nombre="ejecutar" tamano={15} />}{ejecutando ? 'Ejecutando…' : 'Ejecutar'}</button></div>
            </article>
            <article className="glass-panel console-panel output-panel">
              <div className="panel-heading"><div className="panel-title"><span className="panel-icon"><Icono nombre="archivo" tamano={18} /></span>
                <div><h2>Resultado</h2><span>La respuesta de tu servidor</span></div></div>
                <span className={`output-status ${estadoSalida}`}><span className="tiny-dot" />{etiquetaSalida}</span></div>
              <div className={`output-body ${salida ? 'has-output' : ''}`} aria-live="polite" aria-busy={ejecutando}>
                {salida ? <pre className="console-output">{salida}</pre> : <div className="empty-output">
                  <span className="empty-icon"><Icono nombre="consola" tamano={30} /></span><h3>Todo listo para comenzar</h3>
                  <p>Ejecuta un comando y su resultado<br />aparecerá en este espacio.</p><span className="empty-dots" aria-hidden="true">···</span></div>}</div>
              <div className="panel-footer"><span><span className={`tiny-dot ${conectado ? 'online' : conectado === false ? 'offline' : ''}`} />Salida del backend</span>
                <button className="button button-quiet" disabled={ejecutando || !salida} onClick={() => { setSalida(''); setEstadoSalida('espera') }}>
                  <Icono nombre="limpiar" tamano={16} />Limpiar</button></div>
            </article>
          </section>
          <div className="workspace-bottom"><span><Icono nombre="candado" tamano={14} />
            {sesion ? `Los comandos usan la sesión de ${sesion.user} en ${sesion.mount_id}.` : 'Crea y monta una partición para iniciar sesión.'}</span>
            <span>ExtreamFS · Proyecto 2</span></div>
        </>}

        {vista === 'sesion' && (!sesion ? <InicioSesion montajes={montajes} cargando={cargandoMontajes}
          enviando={enviandoSesion || ejecutando} conectado={conectado} error={errorSesion}
          actualizar={() => { setErrorSesion(''); void actualizarMontajes() }} irConsola={() => navegar('consola')}
          iniciar={iniciarSesion} /> : <section className="account-view">
          <p className="section-kicker">ESTÁS EN TU ESPACIO</p><h1>Hola, {sesion.user}<span className="accent-period">.</span></h1>
          <p>Una misma sesión para tu consola y tu sistema de archivos.</p>
          <div className="glass-panel account-panel"><span className="avatar avatar-large">{sesion.user.slice(0, 1).toUpperCase()}</span>
            <div className="account-heading"><h2>{sesion.user}</h2><span className="success-label"><Icono nombre="check" tamano={15} />Sesión activa</span></div>
            <dl className="account-details"><div><dt>Partición</dt><dd>{sesion.mount_id}</dd></div><div><dt>Grupo</dt><dd>{sesion.group}</dd></div>
              <div><dt>Identificador de usuario</dt><dd>{sesion.uid}</dd></div><div><dt>Identificador de grupo</dt><dd>{sesion.gid}</dd></div></dl>
            {errorSesion && <p className="form-error" role="alert">{errorSesion}</p>}
            <div className="account-actions"><button className="button button-primary" onClick={() => navegar('consola')}>Ir a la consola<Icono nombre="flecha" tamano={17} /></button>
              <button className="button button-danger" disabled={ejecutando || enviandoSesion} onClick={() => void cerrarSesion()}>
                {enviandoSesion ? <span className="spinner" /> : <Icono nombre="salir" tamano={17} />}Cerrar sesión</button></div>
          </div></section>)}
        {vista === 'explorador' && (sesion ? <Explorador
          key={`${sesion.mount_id}:${sesion.uid}:${sesion.gid}:${sesion.user}`} sesion={sesion}
          comprobarSesion={actualizar} /> : <section className="protected-view glass-panel">
          <span className="large-icon"><Icono nombre="candado" tamano={26} /></span>
          <h1>Explorador</h1><p>Inicia sesión en una partición para consultar sus archivos.</p>
          <button className="button button-primary" onClick={() => navegar('sesion')}>Iniciar sesión<Icono nombre="flecha" /></button>
        </section>)}
        {vista === 'registros' && <Registros idSesion={sesion?.mount_id || ''} />}
      </div>
    </main>
  </div>
}
