-- HaikenAnime: lets the app see what this mpv window plays.
-- Installed and removed by the mpv plugin settings of HaikenAnime; changes made here are lost.
local utils = require("mp.utils")

-- A window that already has a pipe keeps it.
if mp.get_property("input-ipc-server") == "" then
    mp.set_property("input-ipc-server", "\\\\.\\pipe\\haikenanime-mpv-window-" .. utils.getpid())
end
