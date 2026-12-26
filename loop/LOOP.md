# El loop

Trigger -> tomar siguiente slice de `slices/BACKLOG.md` -> agente maker
implementa en su worktree -> checker mecánico (`scripts/verify.sh`) ->
si falla, el error concreto vuelve al maker (máx. 5 intentos) ->
si pasa, agente reviewer (contexto fresco, solo lectura) revisa el diff ->
humano aprueba y mergea -> actualizar estado en `loop/STATE.md`.

## Roles
- Maker: implementa un slice. No juzga su propio trabajo.
- Checker: scripts deterministas. Es el árbitro; no se edita durante un slice.
- Reviewer: otro agente/modelo, contexto fresco, sin permiso de edición.
- Humano: aprueba slices, desbloquea, mergea. No escribe el código del loop.

## Stop rules
- 5 intentos fallidos en un slice -> escalar con reporte de qué se intentó.
- Mismo error 3 veces -> escalar (la premisa probablemente está mal).
- Presupuesto de tokens/tiempo por slice definido en el propio slice.
- Nada se mergea sin verify en verde + review + aprobación humana.
