# Kernel and driver changes

- Identify the actual kernel tree, configuration, target SDK and driver selected by the image. Follow local kernel C conventions and available APIs.
- Check upstream prerequisites and existing vendor changes before backporting. Preserve ABI and structure layout shared with binary modules, userspace or firmware.
- Review locking, interrupt context, allocation flags, object lifetimes and error unwinding. Keep sleeping operations out of atomic contexts and avoid large stack buffers.
- Check alignment, endianness and integer widths on affected targets. Keep hardware quirks scoped to verified models or revisions.
- For networking changes, review packet ownership, reference counts and relevant acceleration paths. For persistent storage, preserve on-flash formats and failure recovery.
- Pair each kernel security backport with a focused regression test or a documented safe verification procedure. State prerequisites, expected outcomes and cleanup.
- Distinguish compilation, boot, module loading and runtime verification. Report untested hardware explicitly.
