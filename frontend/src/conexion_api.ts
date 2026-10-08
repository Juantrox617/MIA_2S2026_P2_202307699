export const urlBackend = (import.meta.env.VITE_API_URL ?? '')
  .trim()
  .replace(/\/+$/, '')
