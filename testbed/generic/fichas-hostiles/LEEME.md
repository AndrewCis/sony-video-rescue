# Fichas de perfil hostiles — caso de regresión

Una ficha de perfil la escribe **cualquiera**: es un JSON que se comparte junto al vídeo de
referencia. Este banco comprueba que un número absurdo en una ficha no rompe nada.

## El fallo que guarda

`jsonNum` devuelve un `double`, y un `(int)` sobre un double fuera de rango es
comportamiento indefinido — en la práctica, el valor más negativo del tipo:

```
antes:  [h264] Fake  -2147483648x-2147483648 ...  (-8796093022208 MB)
ahora:  [h264] Fake  0x0 ...                      (0 MB)
```

**Y no era cosmético.** La criba dura de resolución de `matchProfile` es
`if (target.width > 0 && e.fp.width > 0)`, así que un `width` **negativo** se la salta — y
esa criba es justo la que evita el caso de la pantalla gris (BITACORA trampa 62). O sea que
una ficha con un número absurdo **desactivaba la protección** en vez de descartarse.

Con `0` la ficha simplemente no puntúa por resolución, que es el comportamiento correcto:
un dato que no se pudo leer no debe valer como dato.

## Cómo se usa

```
untrunc -profile-index testbed\generic\fichas-hostiles
```

**Criterio de aceptación:** ni un solo número negativo, ni en la tabla ni en el
`library.json` que escribe al lado. En concreto, que no aparezcan `-2147483648` ni
`-9223372036854775808`.

## Detalle que cuesta descubrir

El vídeo hermano tiene que llamarse `<base>.profile.MP4`, **no** `<base>.MP4`:
`loadProfileLibrary` quita exactamente los 13 caracteres de `.profile.json` para formar el
nombre. Si no existe el hermano, la ficha se descarta antes de llegar a leer los números y
la prueba no prueba nada.
