CREATE INDEX IF NOT EXISTS recognition_record_status_id ON recognition_record (status, id);
CREATE INDEX IF NOT EXISTS recognition_record_plugin_id ON recognition_record (plugin_id, id);
