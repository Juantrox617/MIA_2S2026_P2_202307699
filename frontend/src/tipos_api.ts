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

export type Particion = {
  name: string
  parent: string
  id: string
  start: number
  size_bytes: number
  type: string
  fit: string
  mounted: boolean
  status: string
  can_explore: boolean
  filesystem: string
}

export type Disco = {
  path: string
  name: string
  available: boolean
  message: string
  size_bytes: number
  fit: string
  signature: number
  created_at: string
  mounted_partitions: number
  partitions: Particion[]
}

export type RespuestaDiscos = { success: boolean; message: string; count: number; disks: Disco[] }
export type RespuestaParticiones = { success: boolean; message: string; disk: Disco }

export type Entrada = {
  name: string
  path: string
  inode: number
  type: 'directory' | 'file'
  size_bytes: number
  uid: number
  gid: number
  permissions: string
  readable: boolean
  created_at: string
  modified_at: string
  accessed_at: string
}

export type RespuestaExplorador = {
  success: boolean
  message: string
  id: string
  filesystem: string
  entry: Entrada
  count?: number
  entries?: Entrada[]
  content?: string
}

export type RegistroJournal = {
  number: number
  operation: string
  path: string
  content: string
  timestamp: number
  date: string
}
export type RespuestaJournal = {
  success: boolean
  message: string
  id: string
  count: number
  capacity: number
  timezone: string
  records: RegistroJournal[]
}
export type Bitmap = { data: string; total: number; used: number; free: number; nul: number }
export type RespuestaPerdida = {
  success: boolean
  message?: string
  id: string
  before: { inodes: Bitmap; blocks: Bitmap }
  after: { inodes: Bitmap; blocks: Bitmap }
}
