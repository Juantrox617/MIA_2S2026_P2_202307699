import { useRef, useState } from 'react'
import type { ChangeEvent } from 'react'
import { urlBackend } from './conexion_api'
import './App.css'

type CommandResponse = {
  success: boolean
  output: string
}

function App() {
  const [commands, setCommands] = useState('')
  const [output, setOutput] = useState('')
  const [isExecuting, setIsExecuting] = useState(false)
  const fileInputRef = useRef<HTMLInputElement>(null)

  const loadScript = async (event: ChangeEvent<HTMLInputElement>) => {
    const file = event.target.files?.[0]

    if (!file) return

    if (!file.name.toLowerCase().endsWith('.smia')) {
      setOutput('Error: el archivo seleccionado debe tener extensión .smia.')
      event.target.value = ''
      return
    }

    setCommands(await file.text())
    setOutput(`Script cargado: ${file.name}`)
    event.target.value = ''
  }

  const executeCommands = async () => {
    if (!commands.trim()) {
      setOutput('Error: ingresa al menos un comando antes de ejecutar.')
      return
    }

    setIsExecuting(true)
    setOutput('Ejecutando comandos...')

    try {
      const response = await fetch(`${urlBackend}/api/commands`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ script: commands }),
      })

      const result = (await response.json()) as CommandResponse
      setOutput(result.output)
    } catch {
      setOutput(
        `Error: no fue posible conectar con ${urlBackend || 'el backend local'}.`,
      )
    } finally {
      setIsExecuting(false)
    }
  }

  return (
    <main className="app-shell">
      <header className="app-header">
        <div>
          <p className="eyebrow">Manejo e Implementación de Archivos</p>
          <h1>ExtreamFS</h1>
        </div>
        <span className="status-badge">Proyecto 2 · Sección B</span>
      </header>

      <section className="workspace" aria-label="Consola de ExtreamFS">
        <article className="panel">
          <div className="panel-heading">
            <div>
              <p className="panel-label">Entrada</p>
              <h2>Comandos</h2>
            </div>

            <div className="actions">
              <input
                ref={fileInputRef}
                className="visually-hidden"
                type="file"
                accept=".smia,text/plain"
                onChange={loadScript}
              />
              <button
                className="button button-secondary"
                type="button"
                onClick={() => fileInputRef.current?.click()}
              >
                Cargar .smia
              </button>
              <button
                className="button button-primary"
                type="button"
                disabled={isExecuting}
                onClick={executeCommands}
              >
                {isExecuting ? 'Ejecutando…' : 'Ejecutar'}
              </button>
            </div>
          </div>

          <textarea
            className="console console-input"
            value={commands}
            onChange={(event) => setCommands(event.target.value)}
            placeholder={'# Escribe tus comandos aquí\nmkdisk -size=10 -unit=M -path=/tmp/disco.mia'}
            spellCheck={false}
            aria-label="Comandos a ejecutar"
          />
        </article>

        <article className="panel">
          <div className="panel-heading">
            <div>
              <p className="panel-label">Salida</p>
              <h2>Resultado del servidor</h2>
            </div>
          </div>

          <pre className="console console-output" aria-live="polite">
            {output || 'La respuesta del backend aparecerá aquí.'}
          </pre>
        </article>
      </section>
    </main>
  )
}

export default App
