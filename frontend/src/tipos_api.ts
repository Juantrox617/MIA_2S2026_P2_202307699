export type SesionUsuario = {
  uid: number
  gid: number
  user: string
  group: string
  mount_id: string
}

export type RespuestaSesion = {
  success: boolean
  message: string
  authenticated: boolean
  session: SesionUsuario | null
}

export type Montaje = {
  id: string
  name: string
  disk: string
  size_bytes: number
  type: string
}

export type RespuestaMontajes = {
  success: boolean
  message?: string
  count: number
  mounts: Montaje[]
}

export type RespuestaComandos = {
  success: boolean
  output: string
  requires_confirmation?: boolean
}
