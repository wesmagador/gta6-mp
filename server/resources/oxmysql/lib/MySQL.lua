-- VI:MP's MySQL.* (oxmysql's and mysql-async's shape), for resources that load it with
--   server_script '@oxmysql/lib/MySQL.lua'   (or '@mysql-async/lib/MySQL.lua')
-- It runs on VI:MP's own database: SQLite in vimp.db beside server.cfg, made on first use. MySQL's common forms
-- (AUTO_INCREMENT, ENGINE=, KEY lines, INSERT IGNORE, ON DUPLICATE KEY UPDATE, NOW()...) are understood.
-- The queries answer at once (the file is local): a callback still runs in a thread of its own, after the call
-- returns, as with oxmysql; `.await` works anywhere.

local function run(sql, params)
	return VimpDbQuery(sql, params)
end

-- (sql, params, cb) or (sql, cb)
local function args(params, cb)
	if type(params) == 'function' then return nil, params end
	return params, cb
end

local function first(rows, cols)
	local row = rows[1]
	if not row then return nil end
	return row[cols and cols[1] or next(row)]
end

local kinds = {}
function kinds.query(sql, params)
	return (run(sql, params))
end
function kinds.single(sql, params)
	local r = run(sql, params)
	return r[1]
end
function kinds.scalar(sql, params)
	return first(run(sql, params))
end
function kinds.insert(sql, params)
	local r = run(sql, params)
	return r.insertId
end
function kinds.update(sql, params)
	local r = run(sql, params)
	return r.affectedRows
end
-- prepare: a list of parameter lists runs the query once for each; one row of one column is its value, one row
-- is that row, an INSERT gives its id and anything else the rows changed.
local function prepared(sql, params)
	local r, cols = run(sql, params)
	if r.affectedRows then
		return r.insertId ~= 0 and r.insertId or r.affectedRows
	end
	if #r == 1 then
		if cols and #cols == 1 then return r[1][cols[1]] end
		return r[1]
	end
	if #r == 0 then return nil end
	return r
end
function kinds.prepare(sql, params)
	if type(params) == 'table' and type(params[1]) == 'table' then
		local out = {}
		for i, p in ipairs(params) do out[i] = prepared(sql, p) end
		return out
	end
	return prepared(sql, params)
end
-- transaction({ { query = sql, values = {...} }, ... }) or ({ sql, sql }, shared params): true or false.
function kinds.transaction(queries, params)
	local ok, why = VimpDbTransaction(queries, params)
	if not ok then print(('^1[oxmysql] transaction failed: %s^7'):format(why)) end
	return ok
end
function kinds.rawExecute(sql, params)
	return (run(sql, params))
end

local function shaped(kind)
	local fn = kinds[kind]
	local api = {}
	api.await = function(sql, params) return fn(sql, params) end
	setmetatable(api, {
		__call = function(_, sql, params, cb, _delay)
			params, cb = args(params, cb)
			local ok, r = pcall(fn, sql, params)
			if not ok then
				-- As oxmysql: the error is printed and the callback is not called. With the query, so that a
				-- callback that never comes is not a mystery.
				local q = type(sql) == 'string' and sql:gsub('%s+', ' '):sub(1, 200) or tostring(sql)
				print(('^1[oxmysql] %s failed, its callback will not run: %s\n  query: %s^7'):format(kind, r, q))
				return nil
			end
			if cb then SetTimeout(0, function() cb(r) end) end
			return r
		end,
	})
	return api
end

MySQL = MySQL or {}
for _, k in ipairs({ 'query', 'single', 'scalar', 'insert', 'update', 'prepare', 'transaction', 'rawExecute' }) do
	MySQL[k] = shaped(k)
end
MySQL.execute = MySQL.query
MySQL.fetch = MySQL.query

function MySQL.ready(cb) SetTimeout(0, cb) end
function MySQL.isReady() return true end
function MySQL.awaitConnection() return true end
-- mysql-async: MySQL.store(sql, cb) hands the query back for later.
function MySQL.store(sql, cb) if cb then cb(sql) end return sql end

-- mysql-async's names.
MySQL.Async = {
	fetchAll = MySQL.query,
	fetchSingle = MySQL.single,
	fetchScalar = MySQL.scalar,
	insert = MySQL.insert,
	execute = MySQL.update,
	transaction = MySQL.transaction,
	prepare = MySQL.prepare,
	store = MySQL.store,
}
MySQL.Sync = {}
for k, v in pairs(MySQL.Async) do
	if k ~= 'store' then MySQL.Sync[k] = v.await end
end
MySQL.Sync.store = MySQL.store
