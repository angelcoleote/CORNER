# CORNER — Precision Touchpad Edge & Corner Control

Aplicación ligera en segundo plano (System Tray) para **Windows 11**, escrita en **C++17 (Win32 API + Raw Input HID)**, que lee en tiempo real las coordenadas absolutas del **Windows Precision Touchpad** y mapea gestos en los 4 bordes y 4 esquinas a controles del sistema.

## Controles por defecto (`config.json`)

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

*(Incluye regla anti-falsos positivos: ignora gestos iniciados en el centro o con más de 1 dedo, recarga automática de `config.json` en caliente, inicio automático opcional con Windows y telemetría en vivo para la interfaz `ui/index.html`).*

## Compilación (MSYS2 / MinGW-w64 UCRT64)

```powershell
mingw32-make
```

Genera `corner.exe` (sin ventana de consola, alojado en la bandeja del sistema).
