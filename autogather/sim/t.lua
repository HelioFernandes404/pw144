-- Mini biblioteca de testes para o simulador.
local Sim = require("sim")

local T = { total = 0, failures = 0 }

function T.case(name, fn)
	T.total = T.total + 1
	Sim.last = nil
	local ok, err = pcall(fn)
	io = Sim.REAL_IO
	if ok then
		print("ok    " .. name)
		return
	end
	T.failures = T.failures + 1
	print("FALHA " .. name .. ": " .. tostring(err))
	if Sim.last then
		local counts, names = {}, {}
		for _, c in ipairs(Sim.last.calls) do
			if not counts[c] then table.insert(names, c) end
			counts[c] = (counts[c] or 0) + 1
		end
		for i, c in ipairs(names) do names[i] = c .. "x" .. counts[c] end
		print("      t=" .. Sim.last.t .. " chamadas: " .. table.concat(names, " "))
		for _, line in ipairs(Sim.last.log) do print("      | " .. line) end
	end
end

function T.eq(got, want, what)
	if got ~= want then
		error(string.format("%s: esperado %s, obtido %s", what or "valor", tostring(want), tostring(got)), 2)
	end
end

function T.ok(cond, what)
	if not cond then error(what or "condicao falsa", 2) end
end

function T.log(w, pattern)
	if not w:has_log(pattern) then error("log sem: " .. pattern, 2) end
end

function T.finish()
	print(string.format("%d/%d ok", T.total - T.failures, T.total))
	os.exit(T.failures == 0 and 0 or 1)
end

return T
