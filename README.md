<p align="center">
  <img src="assets/github-banner.jpg" alt="CORNER — Diseñado para el margen" width="100%" />
</p>

# CORNER — Precision Touchpad Edge & Corner Control

Aplicación ligera en segundo plano (System Tray) para **Windows 11**, escrita en **C++17 (Win32 API + Raw Input HID)**, que lee en tiempo real las coordenadas absolutas del **Windows Precision Touchpad** y mapea gestos en los 4 bordes y 4 esquinas a controles del sistema.

Incluye una interfaz gráfica embebida (servida localmente en `http://127.0.0.1:8765` al hacer doble clic en el icono de la bandeja) con telemetría en vivo por WebSocket, estela táctil en tiempo real, perfiles globales personalizados e inicio automático opcional con Windows.

## Mapa de Zonas (4 Bordes · 4 Esquinas)

<p align="center">
  <img src="assets/zones-diagram.jpg" alt="Diagrama de las 8 zonas de CORNER" width="100%" />
</p>

### Deslizamientos en los 4 Bordes (1 dedo)
- **Borde Derecho:** Subir / bajar volumen maestro (con OSD nativo de Windows 11 o Core Audio).
- **Borde Izquierdo:** Subir / bajar brillo de la pantalla integrada (WMI `root\wmi`).
- **Borde Superior:** Scroll horizontal (configurable a zoom o atajos).
- **Borde Inferior:** Canción siguiente / anterior (`VK_MEDIA_NEXT_TRACK` / `VK_MEDIA_PREV_TRACK`).

### Doble toque en las 4 Esquinas (1 dedo)
- **Superior Derecha:** Silenciar / activar audio.
- **Superior Izquierda:** Silenciar / activar micrófono.
- **Inferior Derecha:** Reproducir / pausar multimedia.
- **Inferior Izquierda:** Captura de pantalla (`Win + Shift + S`).

*(Incluye regla anti-falsos positivos: ignora gestos iniciados en el centro o con más de 1 dedo, recarga automática de `config.json` en caliente y cambio de icono en la bandeja del sistema entre **Activo** y **Pausado**).*

## Uso rápido (sin compilar)

1. Descarga [`corner.exe`](corner.exe) directamente desde este repositorio (y opcionalmente [`config.json`](config.json); si no existe, `corner.exe` lo crea automáticamente al iniciar).
2. Ejecuta `corner.exe` (se aloja en la bandeja del sistema de Windows 11).
3. Haz **doble clic** en el icono de `CORNER` en la bandeja (o clic derecho → **Abrir CORNER**) para abrir el configurador visual.
4. Ajusta zonas, atajos, umbrales o perfiles desde la interfaz: los cambios se guardan y aplican al instante en `config.json`.

## Requisitos para correr la app

- **Sistema operativo:** Windows 11 (x64) *(compatible también con Windows 10)*.
- **Hardware:** **Windows Precision Touchpad** *(puedes verificarlo en Windows en `Configuración → Bluetooth y dispositivos → Panel táctil`)*.
- **Interfaz visual:** **Microsoft Edge** (preinstalado en Windows 11) o cualquier navegador moderno en `http://127.0.0.1:8765`.
- **Dependencias externas:** Ninguna (`corner.exe` está compilado de forma estática y embebe su propia UI e iconos).
- **Nota:** El control de brillo (borde izquierdo) usa WMI (`root\wmi`), por lo que aplica a pantallas integradas de laptop (no a monitores externos).

## Compilación (MSYS2 / MinGW-w64 UCRT64)

```powershell
mingw32-make
```

El proceso de compilación:
1. Embebe `ui/index.html` dentro del binario (`scripts/embed_ui.ps1` → `ui_asset.hpp`).
2. Compila los recursos e iconos (`corner.rc` con `windres`).
3. Genera `corner.exe` sin ventana de consola (`-mwindows`), listo para distribuirse como un ejecutable autónomo.
