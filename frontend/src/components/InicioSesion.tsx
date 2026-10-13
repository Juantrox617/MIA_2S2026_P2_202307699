import { useState } from 'react'
import type { FormEvent } from 'react'
import type { Montaje } from '../tipos_api'
import { Icono } from './Icono'

type Propiedades = {
  montajes: Montaje[]
  cargando: boolean
  enviando: boolean
  conectado: boolean | null
  error: string
  actualizar: () => void
  irConsola: () => void
  iniciar: (usuario: string, clave: string, id: string) => Promise<void>
}

export function InicioSesion({ montajes, cargando, enviando, conectado, error,
  actualizar, irConsola, iniciar }: Propiedades) {
  const [usuario, setUsuario] = useState('')
  const [clave, setClave] = useState('')
  const [id, setId] = useState('')
  const [visible, setVisible] = useState(false)
  const seleccionado = montajes.some(montaje => montaje.id === id) ? id : ''
  const enviar = async (evento: FormEvent<HTMLFormElement>) => {
    evento.preventDefault()
    if (enviando || !usuario.trim() || !clave || !seleccionado) return
    const claveSolicitada = clave
    setClave('')
    await iniciar(usuario, claveSolicitada, seleccionado)
  }

  return <div className="session-layout">
    <section className="session-intro">
      <span className="section-kicker">UN MISMO ESPACIO</span>
      <h1>Una sesión.<br /><span>Todo conectado.</span></h1>
      <p>Entra a tu partición y continúa donde lo dejaste. Ejecuta comandos en la consola
        con tu usuario y sus permisos.</p>
      <div className="session-features">
        <div><span className="feature-icon"><Icono nombre="consola" /></span>
          <span><strong>Consola sincronizada</strong><small>Tu usuario, en cada comando.</small></span></div>
        <div><span className="feature-icon"><Icono nombre="candado" /></span>
          <span><strong>Lectura protegida</strong><small>Acceso según tus permisos.</small></span></div>
      </div>
      <div className="session-note"><span className="tiny-dot" />
        Las cuentas pertenecen al sistema de archivos de cada partición.</div>
    </section>
    <section className="glass-panel login-panel" aria-labelledby="titulo-login">
      <span className="large-icon"><Icono nombre="candado" tamano={26} /></span>
      <h2 id="titulo-login">Inicia sesión</h2>
      <p className="panel-description">Usa una cuenta de tu partición montada.</p>
      <form onSubmit={enviar} className="login-form">
        <label htmlFor="particion">Partición</label>
        <div className="partition-field">
          <select id="particion" value={seleccionado} onChange={evento => setId(evento.target.value)}
            disabled={enviando || cargando} required>
            <option value="">{cargando ? 'Buscando particiones…' : 'Selecciona una partición'}</option>
            {montajes.map(montaje => <option key={montaje.id} value={montaje.id}>
              {montaje.id} · {montaje.name}
            </option>)}
          </select>
          <button className="icon-button inset-button" type="button" onClick={actualizar}
            disabled={cargando || enviando} aria-label="Actualizar particiones" title="Actualizar particiones">
            <Icono nombre="actualizar" className={cargando ? 'spinning' : ''} />
          </button>
        </div>
        {!cargando && montajes.length === 0 && conectado !== false && <div className="inline-notice">
          No hay particiones montadas. <button type="button" onClick={irConsola}>Ir a la consola</button>
        </div>}
        <label htmlFor="usuario">Usuario</label>
        <input id="usuario" name="username" autoComplete="username" value={usuario}
          onChange={evento => setUsuario(evento.target.value)} placeholder="Tu usuario" disabled={enviando} required />
        <label htmlFor="clave">Contraseña</label>
        <div className="password-field">
          <input id="clave" name="password" type={visible ? 'text' : 'password'} autoComplete="current-password"
            value={clave} onChange={evento => setClave(evento.target.value)} placeholder="Tu contraseña" disabled={enviando} required />
          <button type="button" className="password-toggle" onClick={() => setVisible(!visible)}
            aria-label={visible ? 'Ocultar contraseña' : 'Mostrar contraseña'} aria-pressed={visible}>
            <Icono nombre={visible ? 'oculto' : 'ojo'} tamano={18} />
          </button>
        </div>
        {error && <p className="form-error" role="alert">{error}</p>}
        <button className="button button-primary login-submit" type="submit"
          disabled={enviando || cargando || conectado === false || !usuario.trim() || !clave || !seleccionado}>
          {enviando ? <><span className="spinner" /> Iniciando sesión…</>
            : <>Entrar a mi espacio <Icono nombre="flecha" tamano={18} /></>}
        </button>
      </form>
      <p className="login-footnote"><Icono nombre="usuario" tamano={14} />Una sesión activa, compartida con la consola.</p>
    </section>
  </div>
}
