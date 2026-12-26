# oxmysql

[English](#english) · [Español](#español) · [Português](#português) · [Français](#français) · [Deutsch](#deutsch)

## English

oxmysql's API on VI:MP's built-in database, so ESX, QBCore and other resources written for oxmysql run unchanged. There is no MySQL server to install: the data is in SQLite, in `vimp.db` beside `server.cfg`.

- `@oxmysql/lib/MySQL.lua` gives `MySQL.query`, `MySQL.single`, `MySQL.scalar`, `MySQL.insert`, `MySQL.update`, `MySQL.prepare`, `MySQL.transaction` and their `.await` forms.
- `exports.oxmysql` answers the same names (and `_async` / `Sync`), plus the older `execute` and `fetch`.
- SQL is SQLite's: most MySQL queries work as they are; MySQL-only syntax may need changing.

```
ensure oxmysql
```

## Español

La API de oxmysql sobre la base de datos propia de VI:MP, para que ESX, QBCore y otros recursos hechos para oxmysql funcionen sin cambios. No hay que instalar un servidor MySQL: los datos están en SQLite, en `vimp.db` junto a `server.cfg`.

- `@oxmysql/lib/MySQL.lua` da `MySQL.query`, `MySQL.single`, `MySQL.scalar`, `MySQL.insert`, `MySQL.update`, `MySQL.prepare`, `MySQL.transaction` y sus formas `.await`.
- `exports.oxmysql` responde a los mismos nombres (y `_async` / `Sync`), además de los antiguos `execute` y `fetch`.
- El SQL es el de SQLite: la mayoría de las consultas de MySQL funcionan tal cual; la sintaxis exclusiva de MySQL puede necesitar cambios.

```
ensure oxmysql
```

## Português

A API do oxmysql sobre o banco de dados próprio do VI:MP, para que ESX, QBCore e outros recursos feitos para oxmysql funcionem sem mudanças. Não é preciso instalar um servidor MySQL: os dados ficam em SQLite, em `vimp.db` ao lado de `server.cfg`.

- `@oxmysql/lib/MySQL.lua` oferece `MySQL.query`, `MySQL.single`, `MySQL.scalar`, `MySQL.insert`, `MySQL.update`, `MySQL.prepare`, `MySQL.transaction` e suas formas `.await`.
- `exports.oxmysql` responde aos mesmos nomes (e `_async` / `Sync`), além dos antigos `execute` e `fetch`.
- O SQL é o do SQLite: a maioria das consultas MySQL funciona como está; sintaxe exclusiva do MySQL pode precisar de ajustes.

```
ensure oxmysql
```

## Français

L'API d'oxmysql sur la base de données intégrée de VI:MP, pour qu'ESX, QBCore et les autres ressources écrites pour oxmysql fonctionnent sans changement. Aucun serveur MySQL à installer : les données sont en SQLite, dans `vimp.db` à côté de `server.cfg`.

- `@oxmysql/lib/MySQL.lua` fournit `MySQL.query`, `MySQL.single`, `MySQL.scalar`, `MySQL.insert`, `MySQL.update`, `MySQL.prepare`, `MySQL.transaction` et leurs formes `.await`.
- `exports.oxmysql` répond aux mêmes noms (et `_async` / `Sync`), ainsi qu'aux anciens `execute` et `fetch`.
- Le SQL est celui de SQLite : la plupart des requêtes MySQL fonctionnent telles quelles ; la syntaxe propre à MySQL peut demander des ajustements.

```
ensure oxmysql
```

## Deutsch

Die API von oxmysql auf der eingebauten Datenbank von VI:MP, damit ESX, QBCore und andere für oxmysql geschriebene Ressourcen unverändert laufen. Es muss kein MySQL-Server installiert werden: die Daten liegen in SQLite, in `vimp.db` neben `server.cfg`.

- `@oxmysql/lib/MySQL.lua` bietet `MySQL.query`, `MySQL.single`, `MySQL.scalar`, `MySQL.insert`, `MySQL.update`, `MySQL.prepare`, `MySQL.transaction` und ihre `.await`-Formen.
- `exports.oxmysql` antwortet auf dieselben Namen (und `_async` / `Sync`) sowie auf die älteren `execute` und `fetch`.
- Das SQL ist das von SQLite: die meisten MySQL-Abfragen funktionieren unverändert; reine MySQL-Syntax muss eventuell angepasst werden.

```
ensure oxmysql
```
