# MIA_2S2026_P2_202307699

Proyecto 2 de Manejo e Implementación de Archivos, sección B.

El backend utiliza C++17, Crow y CMake. El frontend utiliza React, TypeScript y Vite.

## Configuración del backend

El proceso lee las variables de su entorno:

- `PORT`: puerto HTTP, entre 1 y 65535. El valor predeterminado es `18080`.
- `FRONTEND_ORIGIN`: origen autorizado para las peticiones del navegador, sin ruta ni barra final. El valor predeterminado es `http://localhost:5173`.

En EC2, las variables se configuran en la sección `[Service]` del servicio `servicio_proyecto2.service`. Cuando se publique el frontend, `FRONTEND_ORIGIN` debe coincidir con el origen del sitio de S3.

## Configuración del frontend

`VITE_API_URL` indica la dirección HTTP del backend, incluyendo el puerto. Sin esta variable, el desarrollo local utiliza `/api` mediante el proxy de Vite.

Para publicar en S3, copiar `frontend/.env.production.example` a `frontend/.env.production`, reemplazar `IP_PUBLICA_EC2` por la dirección pública de la instancia y ejecutar `npm run build` dentro de `frontend`.

Vite incorpora esta dirección al compilar. Si cambia la IP pública de EC2, actualizar la variable, compilar nuevamente y volver a subir el contenido de `frontend/dist` a S3.

Los archivos `.env.production`, las llaves y los resultados de compilación están excluidos de Git.

## Despliegue en EC2

La configuración del servicio está en `deploy/servicio_proyecto2.service`. El origen autorizado corresponde al sitio web de S3 del proyecto.

Después de subir los cambios a GitHub, ejecutar dentro de la instancia:

```bash
cd /home/ubuntu/MIA_2S2026_P2_202307699
git pull --ff-only
cmake -S backend -B backend/build -DCMAKE_BUILD_TYPE=Release
cmake --build backend/build --parallel 1
sudo install -m 644 deploy/servicio_proyecto2.service /etc/systemd/system/servicio_proyecto2.service
sudo systemctl daemon-reload
sudo systemctl enable servicio_proyecto2
sudo systemctl restart servicio_proyecto2
sudo systemctl status servicio_proyecto2 --no-pager
```

Para comprobar la conexión desde el navegador, abrir el endpoint HTTP de S3 y ejecutar `mounted` en la terminal de la página. La respuesta debe listar los montajes actuales o indicar que no hay particiones montadas.

Los discos `.mia` permanecen en el almacenamiento de la instancia. Las sesiones y los montajes están en memoria y se deben realizar nuevamente al reiniciar el backend.
