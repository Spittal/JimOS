-- The module kind "tape" is now "multitrack" (tools/mkjmod.py's KINDS): the tape is a module of that kind, not the kind
-- itself. The module file stores a number (4), so no file changes; only the name kept here does. Apply it with the
-- deploy that knows the new name: a site and a database that disagree leave the kind out of the modules page.

UPDATE modules SET kind = 'multitrack' WHERE kind = 'tape';
UPDATE releases SET kind = 'multitrack' WHERE kind = 'tape';
