SELECT media_id, episode,
       rtrim(root_path, '/\\')
           || CASE WHEN instr(root_path, '\') > 0 THEN '\' ELSE '/' END
           || ltrim(relative_path, '/\\') AS path
FROM local_files
WHERE file_name = :file_name COLLATE NOCASE
  AND media_kind = 'anime'
  AND recognition_state = 'associated'
  AND typeof(episode) = 'integer';
