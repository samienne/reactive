subdir('btl')
subdir('ase')
subdir('avg')
subdir('bq')
subdir('bqui')
subdir('r3')
subdir('r3ui')
subdir('testapp1')
subdir('inspectorapp')
subdir('renderviewapp')
subdir('r3app')
subdir('r3shot')

# The synthanim repository builds these itself against reactive as a
# subproject; building them here too would clash on target names.
if not meson.is_subproject()
  subdir('synthanim')
  subdir('animview')
  subdir('synthanimsearch')
endif
