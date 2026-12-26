-- exports.oxmysql:query(sql, params, cb) and the rest, for resources that call oxmysql's exports instead of
-- loading lib/MySQL.lua. The database is VI:MP's (SQLite, vimp.db beside server.cfg).
local lib = LoadResourceFile(GetCurrentResourceName(), 'lib/MySQL.lua')
load(lib, '@oxmysql/lib/MySQL.lua')()

local function export(name, api)
	exports(name, function(sql, params, cb) return api(sql, params, cb) end)
	exports(name .. '_async', function(sql, params) return api.await(sql, params) end)
	exports(name .. 'Sync', function(sql, params) return api.await(sql, params) end)
end
for _, k in ipairs({ 'query', 'single', 'scalar', 'insert', 'update', 'prepare', 'transaction', 'rawExecute' }) do
	export(k, MySQL[k])
end
-- Older names (oxmysql 1.x, ghmattimysql).
export('execute', MySQL.query)
export('fetch', MySQL.query)
exports('isReady', function() return true end)
exports('awaitConnection', function() return true end)

print('database ready: SQLite (MySQL.* and exports.oxmysql answer from it)')
