function mesh_utils()
    fprintf('Mesh Utilities for Metamaterial Simulation\n');
    fprintf('Usage:\n');
    fprintf('  mesh_utils.generate_structured(params)\n');
    fprintf('  mesh_utils.generate_srr(params)\n');
    fprintf('  mesh_utils.generate_photonic_crystal(params)\n');
end

function [nodes, elements, materials] = generate_structured(params)
    if nargin < 1
        params = struct();
    end
    
    nx = get_field(params, 'nx', 10);
    ny = get_field(params, 'ny', 10);
    nz = get_field(params, 'nz', 10);
    dx = get_field(params, 'dx', 0.01);
    
    nodes = zeros(nx * ny * nz, 3);
    node_idx = 1;
    node_map = zeros(nx, ny, nz);
    
    for k = 1:nz
        for j = 1:ny
            for i = 1:nx
                nodes(node_idx, :) = [(i-1)*dx, (j-1)*dx, (k-1)*dx];
                node_map(i, j, k) = node_idx;
                node_idx = node_idx + 1;
            end
        end
    end
    
    num_elems = (nx-1) * (ny-1) * (nz-1);
    elements = zeros(num_elems, 10);
    elem_idx = 1;
    
    for k = 1:nz-1
        for j = 1:ny-1
            for i = 1:nx-1
                n = [
                    node_map(i, j, k) - 1,
                    node_map(i+1, j, k) - 1,
                    node_map(i, j+1, k) - 1,
                    node_map(i+1, j+1, k) - 1,
                    node_map(i, j, k+1) - 1,
                    node_map(i+1, j, k+1) - 1,
                    node_map(i, j+1, k+1) - 1,
                    node_map(i+1, j+1, k+1) - 1
                ];
                elements(elem_idx, :) = [elem_idx, 0, n];
                elem_idx = elem_idx + 1;
            end
        end
    end
    
    materials = [1.0, 1.0, 0.0];
    
    fprintf('Generated structured mesh: %d nodes, %d elements\n', size(nodes, 1), size(elements, 1));
end

function [nodes, elements, materials] = generate_srr(params)
    fprintf('Generating SRR array...\n');
    
    num_units_x = get_field(params, 'num_units_x', 3);
    num_units_y = get_field(params, 'num_units_y', 3);
    period = get_field(params, 'period', 10e-3);
    resolution = get_field(params, 'resolution', 1e-3);
    
    total_x = num_units_x * period;
    total_y = num_units_y * period;
    thickness = get_field(params, 'thickness', 1.6e-3);
    
    nx = round(total_x / resolution) + 1;
    ny = round(total_y / resolution) + 1;
    nz = round(thickness / resolution) + 1;
    
    nodes = zeros(nx * ny * nz, 3);
    node_idx = 1;
    node_map = zeros(nx, ny, nz);
    
    for k = 1:nz
        for j = 1:ny
            for i = 1:nx
                nodes(node_idx, :) = [(i-1)*resolution - total_x/2, ...
                                      (j-1)*resolution - total_y/2, ...
                                      (k-1)*resolution];
                node_map(i, j, k) = node_idx;
                node_idx = node_idx + 1;
            end
        end
    end
    
    materials = [
        1.0, 1.0, 0.0;
        4.4, 1.0, 0.02;
        1e7, 1.0, 59.6e6
    ];
    
    num_elems = (nx-1) * (ny-1) * (nz-1);
    elements = zeros(num_elems, 10);
    elem_idx = 1;
    
    srr_size = get_field(params, 'srr_size', 8e-3);
    srr_width = get_field(params, 'srr_width', 1e-3);
    srr_gap = get_field(params, 'srr_gap', 1e-3);
    
    for k = 1:nz-1
        for j = 1:ny-1
            for i = 1:nx-1
                cx = (i-0.5)*resolution - total_x/2;
                cy = (j-0.5)*resolution - total_y/2;
                cz = (k-0.5)*resolution;
                
                unit_x = floor((cx + total_x/2) / period);
                unit_y = floor((cy + total_y/2) / period);
                local_x = cx - unit_x * period - period/2 + period/2;
                local_y = cy - unit_y * period - period/2 + period/2;
                
                n0 = node_map(i, j, k) - 1;
                n1 = node_map(i+1, j, k) - 1;
                n2 = node_map(i, j+1, k) - 1;
                n3 = node_map(i+1, j+1, k) - 1;
                n4 = node_map(i, j, k+1) - 1;
                n5 = node_map(i+1, j, k+1) - 1;
                n6 = node_map(i, j+1, k+1) - 1;
                n7 = node_map(i+1, j+1, k+1) - 1;
                
                mat_id = 0;
                
                if cz > thickness * 0.4 && cz < thickness * 0.6
                    mat_id = 1;
                end
                
                if cz > thickness * 0.55 && cz < thickness * 0.85
                    r = sqrt(local_x^2 + local_y^2);
                    if r > srr_size/2 - srr_width && r < srr_size/2
                        if abs(local_y) > srr_gap/2 || local_x < 0
                            mat_id = 2;
                        end
                    end
                end
                
                elements(elem_idx, :) = [elem_idx, mat_id, n0, n1, n2, n3, n4, n5, n6, n7];
                elem_idx = elem_idx + 1;
            end
        end
    end
    
    fprintf('Generated SRR mesh: %d nodes, %d elements\n', size(nodes, 1), size(elements, 1));
end

function export_mesh_to_json(nodes, elements, materials, filename)
    fprintf('Exporting mesh to %s...\n', filename);
    
    mesh_data = struct();
    mesh_data.nodes = num2cell(nodes, 2);
    mesh_data.materials = struct(...
        'epsilon_r', num2cell(materials(:, 1)), ...
        'mu_r', num2cell(materials(:, 2)), ...
        'conductivity', num2cell(materials(:, 3)) ...
    );
    
    elem_list = cell(size(elements, 1), 1);
    for e = 1:size(elements, 1)
        elem_list{e} = struct(...
            'id', elements(e, 1), ...
            'material_id', elements(e, 2), ...
            'nodes', num2cell(elements(e, 3:end)) ...
        );
    end
    mesh_data.elements = elem_list;
    
    json_str = jsonencode(mesh_data);
    fid = fopen(filename, 'w');
    fprintf(fid, '%s', json_str);
    fclose(fid);
    
    fprintf('Mesh exported successfully\n');
end

function visualize_mesh(nodes, elements)
    figure;
    
    scatter3(nodes(:,1), nodes(:,2), nodes(:,3), 5, 'filled', 'b');
    hold on;
    
    max_elems = min(1000, size(elements, 1));
    for e = 1:max_elems
        node_ids = elements(e, 3:end) + 1;
        x = nodes(node_ids, 1);
        y = nodes(node_ids, 2);
        z = nodes(node_ids, 3);
        
        faces = [1 2 4 3; 1 2 6 5; 2 4 8 6; 4 3 7 8; 3 1 5 7; 5 6 8 7];
        patch('Vertices', [x y z], 'Faces', faces, ...
              'FaceColor', 'cyan', 'FaceAlpha', 0.3, 'EdgeColor', 'blue');
    end
    
    xlabel('X (m)');
    ylabel('Y (m)');
    zlabel('Z (m)');
    title('Finite Element Mesh');
    axis equal;
    grid on;
end

function val = get_field(s, field, default)
    if isfield(s, field)
        val = s.(field);
    else
        val = default;
    end
end
