import nuke
nuke.menu('Nodes').addCommand('Custom/Intel OIDN Denoise', 'nuke.createNode("IntelOIDNDenoise")', icon='IntelOIDN.png')
nuke.menu('Nodes').addCommand('Filter/Intel OIDN Denoise', 'nuke.createNode("IntelOIDNDenoise")', icon='IntelOIDN.png')
